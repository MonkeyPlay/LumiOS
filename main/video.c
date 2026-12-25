/* Three tasks: one reads the card ahead, one plays the sound, and the caller draws. The sound
 * is the clock, so a slow moment costs a picture and not a word. The decoder makes strips of 16
 * lines in internal RAM, which go straight to the screen: no room for a whole picture is needed. */
#include "video.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "audio.h"
#include "bsp/esp-bsp.h"
#include "driver/usb_serial_jtag.h"
#include "esp_heap_caps.h"
#include "esp_jpeg_dec.h"
#include "esp_log.h"
#include "esp_lv_adapter.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/message_buffer.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"

#define SCREEN      466
#define LINES       16
#define STRIP       (SCREEN * LINES * 2)
#define READ_BYTES  (16 * 1024)
#define PICTURE_MAX (64 * 1024)
#define SOUND_RING  (64 * 1024)  /* 2 s */
#define RING_MIN    (128 * 1024)
#define RING_MAX    (512 * 1024)
#define AHEAD       (AUDIO_RATE * 2 / 2) /* bytes of sound in hand at the start, 0.5 s */
#define DELAY_US    90000        /* from audio_play() to the speaker: its six buffers of 15 ms */
#define PIECE_BYTES (8 * 1024)   /* of the screen driver, as in display.c */
#define WAIT        pdMS_TO_TICKS(20)

#define ID(a, b, c, d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)

static const char *TAG = "video";

typedef struct {
    /* The file, read in large pieces: small ones are slow. */
    int fd;
    uint8_t *piece;
    size_t have, at;
    int64_t read_us, read_bytes;

    /* What the start of the file says. */
    int streams, video, audio;       /* -1: none */
    uint32_t width, height, scale, rate;
    bool sound_ok;

    uint8_t *picture_in;             /* the reader puts a picture together here */
    MessageBufferHandle_t pictures;  /* one byte stands for a picture that is not there */
    StreamBufferHandle_t sound;
    volatile bool ready;             /* the start was read */
    volatile bool eof;
    volatile bool go;                /* the sound may start */
    volatile bool quit;
    volatile bool *stop;
    volatile uint32_t played;        /* samples, with silence */
    uint32_t missing;                /* times the sound came too late */
    SemaphoreHandle_t done;          /* given by each task at its end */
} film_t;

static bool stopped(const film_t *f)
{
    return f->quit || *f->stop;
}

/* ---- Reading ---- */

/* Copy the next `size` bytes, or skip them with to = NULL. False at the end of the file. */
static bool take(film_t *f, void *to, size_t size)
{
    uint8_t *out = to;
    while (size) {
        if (f->at == f->have) {
            if (!to && size > READ_BYTES) {
                size_t jump = size / READ_BYTES * READ_BYTES;
                if (lseek(f->fd, jump, SEEK_CUR) < 0) {
                    return false;
                }
                size -= jump;
                continue;
            }
            int64_t start = esp_timer_get_time();
            ssize_t got = read(f->fd, f->piece, READ_BYTES);
            f->read_us += esp_timer_get_time() - start;
            if (got <= 0) {
                return false;
            }
            f->read_bytes += got;
            f->have = got;
            f->at = 0;
        }
        size_t n = f->have - f->at < size ? f->have - f->at : size;
        if (out) {
            memcpy(out, f->piece + f->at, n);
            out += n;
        }
        f->at += n;
        size -= n;
    }
    return true;
}

static uint32_t u32(const uint8_t *p)
{
    return ID(p[0], p[1], p[2], p[3]);
}

static uint32_t u16(const uint8_t *p)
{
    return p[0] | p[1] << 8;
}

static bool send_picture(film_t *f, const void *data, size_t size)
{
    while (!stopped(f)) {
        if (xMessageBufferSend(f->pictures, data, size, WAIT)) {
            return true;
        }
    }
    return false;
}

static bool pass_sound(film_t *f, size_t size)
{
    uint8_t part[256];
    while (size) {
        size_t n = size < sizeof(part) ? size : sizeof(part);
        if (!take(f, part, n)) {
            return false;
        }
        for (size_t sent = 0; sent < n;) {
            if (stopped(f)) {
                return false;
            }
            sent += xStreamBufferSend(f->sound, part + sent, n - sent, WAIT);
        }
        size -= n;
    }
    return true;
}

/* A block of the file, whatever list it is in. False at the end or if the film is stopped. */
static bool next_block(film_t *f)
{
    static uint32_t kind; /* of the stream that is being described */
    uint8_t head[64];
    if (!take(f, head, 8)) {
        return false;
    }
    uint32_t id = u32(head), size = u32(head + 4), padded = size + (size & 1);
    if (id == ID('R', 'I', 'F', 'F') || id == ID('L', 'I', 'S', 'T')) {
        if (!take(f, head, 4)) {
            return false;
        }
        if (u32(head) == ID('m', 'o', 'v', 'i')) {
            f->ready = true;
        } else if (u32(head) == ID('I', 'N', 'F', 'O')) {
            return size >= 4 && take(f, NULL, padded - 4);
        }
        return true; /* its content comes next */
    }
    bool header = id == ID('s', 't', 'r', 'h'), format = id == ID('s', 't', 'r', 'f');
    if (!f->ready && (header || format) && size >= 16) {
        size_t n = size < sizeof(head) ? size : sizeof(head);
        memset(head, 0, sizeof(head));
        if (!take(f, head, n) || !take(f, NULL, padded - n)) {
            return false;
        }
        if (header) {
            kind = u32(head);
            if (kind == ID('v', 'i', 'd', 's') && f->video < 0) {
                f->video = f->streams;
                f->scale = u32(head + 20);
                f->rate = u32(head + 24);
            } else if (kind == ID('a', 'u', 'd', 's') && f->audio < 0) {
                f->audio = f->streams;
            }
            f->streams++;
        } else if (f->streams - 1 == f->video) {
            f->width = u32(head + 4);
            f->height = u32(head + 8);
        } else if (f->streams - 1 == f->audio) {
            f->sound_ok = u16(head) == 1 && u16(head + 2) == 1 && u32(head + 4) == AUDIO_RATE && u16(head + 14) == 16;
        }
        return true;
    }
    int stream = (id & 0xff) - '0';
    stream = stream * 10 + (int)(id >> 8 & 0xff) - '0';
    if (f->ready && id >> 16 == ('d' | 'c' << 8) && stream == f->video) {
        if (size <= 1 || size > PICTURE_MAX) {
            return take(f, NULL, padded) && send_picture(f, "", 1);
        }
        return take(f, f->picture_in, size) && take(f, NULL, padded - size) && send_picture(f, f->picture_in, size);
    }
    if (f->ready && id >> 16 == ('w' | 'b' << 8) && stream == f->audio && f->sound_ok) {
        return pass_sound(f, size & ~1u) && take(f, NULL, padded - (size & ~1u));
    }
    return take(f, NULL, padded);
}

/* The tasks have their stacks in PSRAM, so the caller deletes them. */
static void end_task(film_t *f)
{
    xSemaphoreGive(f->done);
    vTaskSuspend(NULL);
}

static void read_task(void *arg)
{
    film_t *f = arg;
    while (!stopped(f) && next_block(f)) {
    }
    f->eof = true;
    end_task(f);
}

/* ---- Sound ---- */

static void sound_task(void *arg)
{
    film_t *f = arg;
    static int16_t pcm[AUDIO_BLOCK];
    size_t late = 0; /* bytes that silence was played for, and that are now left out */
    while (!f->go && !stopped(f)) {
        vTaskDelay(1);
    }
    while (!stopped(f)) {
        size_t got = 0;
        while (late && (got = xStreamBufferReceive(f->sound, pcm, late < sizeof(pcm) ? late : sizeof(pcm), 0))) {
            late -= got;
        }
        got = late ? 0 : xStreamBufferReceive(f->sound, pcm, sizeof(pcm), 0);
        if (got < sizeof(pcm)) {
            memset((uint8_t *)pcm + got, 0, sizeof(pcm) - got);
            if (!f->eof && f->sound_ok) {
                late += sizeof(pcm) - got;
                f->missing++;
            }
        }
        audio_play(pcm, AUDIO_BLOCK, NULL); /* blocks, which makes it a clock */
        f->played += AUDIO_BLOCK;
    }
    end_task(f);
}

static int64_t clock_us(const film_t *f)
{
    return (int64_t)f->played * 1000000 / AUDIO_RATE - DELAY_US;
}

/* ---- Pictures ---- */

static void blit(int x, int y, int w, int h, const void *pixels)
{
    /* Waits until the strip before was sent, so two strips can take turns. */
    esp_lv_adapter_dummy_draw_blit(lv_display_get_default(), x, y, x + w, y + h, pixels, false);
}

static bool draw(jpeg_dec_handle_t decoder, film_t *f, uint8_t *picture, size_t size, uint8_t *const strips[2])
{
    jpeg_dec_io_t io = {.inbuf = picture, .inbuf_len = size};
    jpeg_dec_header_info_t info;
    int count = 0, bytes = 0;
    if (jpeg_dec_parse_header(decoder, &io, &info) != JPEG_ERR_OK || info.width != f->width || info.height != f->height ||
        jpeg_dec_get_outbuf_len(decoder, &bytes) != JPEG_ERR_OK || bytes > STRIP ||
        jpeg_dec_get_process_count(decoder, &count) != JPEG_ERR_OK) {
        return false;
    }
    int x = (SCREEN - f->width) / 2 & ~1, y = (SCREEN - f->height) / 2 & ~1, end = y + f->height;
    for (int i = 0; i < count && y < end; i++) {
        io.outbuf = strips[i & 1];
        if (jpeg_dec_process(decoder, &io) != JPEG_ERR_OK) {
            return false;
        }
        int lines = io.out_size / (f->width * 2);
        blit(x, y, f->width, lines, io.outbuf);
        y += lines;
    }
    return true;
}

/* The face is drawn through these pieces of internal RAM. A film does not need them, but if
 * others split them meanwhile, parts of the face are missing afterwards. */
static void *s_kept[CONFIG_BSP_LCD_TRANS_QUEUE_DEPTH];

static void take_screen(void)
{
    int held = 0;
    esp_lv_adapter_set_dummy_draw(lv_display_get_default(), true);
    for (int i = 0; i < CONFIG_BSP_LCD_TRANS_QUEUE_DEPTH; i++) {
        s_kept[i] = heap_caps_aligned_alloc(64, PIECE_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        held += s_kept[i] != NULL;
    }
    if (held < CONFIG_BSP_LCD_TRANS_QUEUE_DEPTH) {
        ESP_LOGW(TAG, "only %d pieces kept for the face", held);
    }
}

static void give_screen(void)
{
    for (int i = 0; i < CONFIG_BSP_LCD_TRANS_QUEUE_DEPTH; i++) {
        heap_caps_free(s_kept[i]);
        s_kept[i] = NULL;
    }
    esp_lv_adapter_set_dummy_draw(lv_display_get_default(), false); /* draws the face again */
}

static const char *show(film_t *f, uint8_t *picture, uint8_t *const strips[2])
{
    jpeg_dec_config_t config = DEFAULT_JPEG_DEC_CONFIG();
    config.output_type = JPEG_PIXEL_FORMAT_RGB565_BE;
    config.block_enable = true;
    jpeg_dec_handle_t decoder;
    if (jpeg_dec_open(&config, &decoder) != JPEG_ERR_OK) {
        return "no memory for the decoder";
    }
    ESP_LOGI(TAG, "playing: internal free=%u largest=%u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    memset(strips[0], 0, STRIP);
    for (int y = 0; y < SCREEN; y += LINES) {
        blit(0, y, SCREEN, SCREEN - y < LINES ? SCREEN - y : LINES, strips[0]);
    }

    unsigned number = 0, slowest = 0, shown = 0, skipped = 0, bad = 0;
    int64_t work = 0, worst = 0, behind = 0, most_behind = 0;
    const int64_t each = 1000000LL * f->scale / f->rate;
    while (!stopped(f)) {
        size_t size = xMessageBufferReceive(f->pictures, picture, PICTURE_MAX, WAIT);
        if (!size) {
            if (f->eof && xMessageBufferIsEmpty(f->pictures)) {
                break;
            }
            continue;
        }
        while (!f->go && !stopped(f)) {
            f->go = f->eof || !f->sound_ok || xStreamBufferBytesAvailable(f->sound) >= AHEAD ||
                    xMessageBufferSpacesAvailable(f->pictures) < PICTURE_MAX;
            vTaskDelay(1);
        }
        int64_t due = (int64_t)number++ * 1000000 * f->scale / f->rate, now;
        while ((now = clock_us(f)) < due && !stopped(f)) {
            vTaskDelay(pdMS_TO_TICKS(2));
        }
        if (size == 1 || now - due > each) {
            skipped++;
            continue;
        }
        int64_t start = esp_timer_get_time();
        if (!draw(decoder, f, picture, size, strips)) {
            bad++;
            continue;
        }
        int64_t took = esp_timer_get_time() - start, late = clock_us(f) - due;
        shown++;
        work += took;
        behind += late;
        if (took > worst) {
            worst = took;
            slowest = number;
        }
        most_behind = late > most_behind ? late : most_behind;
    }
    while (!stopped(f) && f->sound_ok && !xStreamBufferIsEmpty(f->sound)) {
        vTaskDelay(WAIT);
    }
    double seconds = f->played / (double)AUDIO_RATE;
    ESP_LOGI(TAG, "%.1f s: %u pictures shown (%.1f a second), %u skipped, %u bad", seconds, shown,
             seconds ? shown / seconds : 0, skipped, bad);
    ESP_LOGI(TAG, "drawing one takes %lld ms, at most %lld (picture %u); complete %lld ms after its sound, at most %lld",
             shown ? work / shown / 1000 : 0, worst / 1000, slowest, shown ? behind / shown / 1000 : 0, most_behind / 1000);
    ESP_LOGI(TAG, "card %lld KB/s, needs %.0f KB/s; sound late %u times",
             f->read_us ? f->read_bytes * 1000000 / 1024 / f->read_us : 0,
             seconds ? f->read_bytes / 1024.0 / seconds : 0, (unsigned)f->missing);
    jpeg_dec_close(decoder);
    return bad && !shown ? "pictures cannot be read" : "ok";
}

const char *video_play(const char *path, void *fast, size_t fast_size, void *big, size_t big_size,
                       volatile bool *stop)
{
    static film_t film;
    film_t *f = &film;
    if (fast_size < 2 * STRIP + READ_BYTES || big_size < 2 * PICTURE_MAX + SOUND_RING + RING_MIN) {
        return "not enough memory";
    }
    size_t ring = big_size - 2 * PICTURE_MAX - SOUND_RING;
    ring = ring > RING_MAX ? RING_MAX : ring;
    uint8_t *in = fast, *out = big;
    uint8_t *const strips[2] = {in + READ_BYTES, in + READ_BYTES + STRIP};
    *f = (film_t){.piece = in, .picture_in = out + PICTURE_MAX, .video = -1, .audio = -1, .stop = stop};
    f->fd = open(path, O_RDONLY);
    if (f->fd < 0) {
        return "no such file";
    }
    take_screen(); /* before anything else takes memory */
    static StaticStreamBuffer_t sound, pictures;
    f->sound = xStreamBufferCreateStatic(SOUND_RING, 1, out + 2 * PICTURE_MAX, &sound);
    f->pictures = xMessageBufferCreateStatic(ring, out + 2 * PICTURE_MAX + SOUND_RING, &pictures);
    f->done = xSemaphoreCreateCounting(2, 0);
    TaskHandle_t reader = NULL, speaker = NULL;
    const char *result = "no memory for the tasks";
    if (f->done && xTaskCreatePinnedToCoreWithCaps(read_task, "film", 4096, f, 5, &reader, 1, MALLOC_CAP_SPIRAM) != pdPASS) {
        reader = NULL;
    }
    if (reader && xTaskCreatePinnedToCoreWithCaps(sound_task, "film_sound", 4096, f, 12, &speaker, 1, MALLOC_CAP_SPIRAM) != pdPASS) {
        speaker = NULL;
    }
    if (speaker) {
        while (!f->ready && !f->eof && !stopped(f)) {
            vTaskDelay(1);
        }
        ESP_LOGI(TAG, "%ux%u, %.1f pictures a second, sound %s, %u KB read ahead", (unsigned)f->width, (unsigned)f->height,
                 f->scale ? (double)f->rate / f->scale : 0, f->audio < 0 ? "none" : f->sound_ok ? "ok" : "in another format",
                 (unsigned)(ring / 1024));
        if (stopped(f)) {
            result = "ok";
        } else if (!f->ready || f->video < 0 || !f->width || !f->height || f->width > SCREEN || f->height > SCREEN ||
                   f->width % 16 || f->height % 16 || !f->scale || !f->rate || f->rate / f->scale > 60) {
            result = "not a film Pip can show";
        } else if (f->audio >= 0 && !f->sound_ok) {
            result = "the sound must be 16 kHz mono, 16 bit";
        } else {
            result = show(f, out, strips);
        }
    }
    f->quit = true;
    for (int i = 0; i < (reader != NULL) + (speaker != NULL); i++) {
        xSemaphoreTake(f->done, portMAX_DELAY);
    }
    vTaskDelay(pdMS_TO_TICKS(10)); /* until both are suspended */
    if (reader) {
        vTaskDeleteWithCaps(reader);
    }
    if (speaker) {
        vTaskDeleteWithCaps(speaker);
    }
    if (f->done) {
        vSemaphoreDelete(f->done);
    }
    close(f->fd);
    give_screen(); /* after everything was returned */
    return result;
}

/* ---- Test build ---- */

#define PATIENCE_MS 4000

void video_receive(const char *path, void *fast, size_t fast_size)
{
    /* The driver drops what does not fit, so the sender waits for a line after each piece. */
    usb_serial_jtag_driver_config_t config = {.tx_buffer_size = 256, .rx_buffer_size = READ_BYTES + 4096};
    if (usb_serial_jtag_driver_install(&config) != ESP_OK) {
        return;
    }
    uint8_t *buffer = fast;
    char line[48];
    size_t n = 0, size = 0;
    unsigned long want = 0;
    int64_t end = esp_timer_get_time() + PATIENCE_MS * 1000;
    ESP_LOGI(TAG, "send a film now");
    while (esp_timer_get_time() < end && !size) {
        char c;
        if (usb_serial_jtag_read_bytes(&c, 1, WAIT) != 1) {
            continue;
        }
        if (c != '\n') {
            line[n < sizeof(line) - 1 ? n++ : n] = c;
            continue;
        }
        line[n] = '\0';
        n = 0;
        if (sscanf(line, "@FILM %zu %lx", &size, &want) != 2) {
            size = 0;
        }
    }
    if (size) {
        char part[64];
        snprintf(part, sizeof(part), "%s.new", path);
        char *dot = strrchr(part, '/'); /* 8.3 names only */
        strcpy(dot ? dot + 1 : part, "new.tmp");
        int fd = open(part, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        uint32_t crc = 0;
        size_t left = size;
        bool ok = fd >= 0;
        int64_t start = esp_timer_get_time();
        ESP_LOGI(TAG, "receiving %u bytes", (unsigned)size);
        while (ok && left) {
            size_t piece = left < READ_BYTES ? left : READ_BYTES, have = 0;
            while (have < piece) {
                int got = usb_serial_jtag_read_bytes(buffer + have, piece - have, pdMS_TO_TICKS(3000));
                if (got <= 0) {
                    break;
                }
                have += got;
            }
            crc = esp_rom_crc32_le(crc, buffer, have);
            ok = have == piece && write(fd, buffer, have) == have;
            left -= have;
            printf("@MORE\n");
            fflush(stdout);
        }
        if (fd >= 0) {
            ok &= close(fd) == 0;
        }
        ok &= crc == want;
        if (ok) {
            unlink(path);
            ok = rename(part, path) == 0;
        } else if (fd >= 0) {
            unlink(part);
        }
        ESP_LOGI(TAG, "film %s, %lld s", ok ? "stored" : "NOT stored", (esp_timer_get_time() - start) / 1000000);
    }
    usb_serial_jtag_driver_uninstall();
}
