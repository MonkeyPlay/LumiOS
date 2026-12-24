/* Hold the face and speak, release, and Pip repeats the words in its own voice. A tap
 * makes Pip say a line. Nothing is stored or sent, except in a developer build while the
 * relay runs on the connected computer: then Pip sends it the words and says the answer. */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio.h"
#include "bsp/esp-bsp.h"
#include "chat.h"
#include "display.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "motion.h"
#include "pet.h"
#include "selftest.h"
#include "speech_gate.h"
#include "stt.h"
#include "voice.h"
#include "yawn.h"

#define PEEK_MS     2500
#define NAP_MS      20000 /* after sleeping this long, Pip yawns when tapped */
#define LOVE_MS     1500 /* hearts stay this long after speaking */
#define VOLUME      97 /* 100 clips the loudest sounds of the Ito voice */
#define LISTEN_MAX_MS 12000 /* silence included; the recogniser takes 8.28 s of speech */
#define TICK_MS     30
#define PICKED_MS   900 /* the surprised face when picked up */
#define HOLD_MS     250 /* a longer touch is a hold; words said before that are lost */
#define TAIL_BLOCKS 15  /* listen up to 300 ms longer if the face is released during a word */
#define TAIL_QUIET  5   /* but only until it was quiet for this many blocks */
#define STRAY_MS    600 /* a hold this short without words was meant as a tap */
#define SORRY       "Hmm? Can you say that again?"
#define LOST        "Oh, my thoughts floated away. Can you ask me again?"

static const char *TAG = "lumios";
static const pet_t *s_pet = &pet_pip;

/* Internal RAM for the recogniser and the voice, which never run at the same time. It is
 * kept, because later the free memory is too split for a block of this size. */
static uint8_t *s_fast;
#define FAST_BYTES STT_SRAM_DEFAULT

/* The same in PSRAM. Otherwise a network connection made while Pip listens can land in the
 * middle of the free memory, and the recogniser could not open again. */
static uint8_t *s_big;
static uint32_t s_big_bytes;

/* What Pip says when tapped, in turn. Nobody asked anything, so each must make
 * sense alone. Lines with names go into lines_local.h, which git ignores: one "..." and a
 * comma per line. */
static const char *const s_lines[] = {
#if __has_include("lines_local.h")
#include "lines_local.h"
#endif
    "I was just resting my whiskers.",
    "Oh, hello! I was dreaming about puddles.",
    "That tickles! Do it again.",
    "Munch, munch. I love crunchy grass.",
    "Splish, splash! Capybaras are very good swimmers.",
    "Psst! Little birds like to sit on my back.",
    "Is it bath time? I love warm water.",
    "Look at my big nose! It wiggles when I'm happy.",
    "Ahh, a sunny spot. Just right for a nap.",
    "I have funny feet! They help me paddle.",
    "Come and sit with me. Capybaras love company.",
    "Is it snack time yet? My tummy is rumbling.",
};

/* After "Whoa!", in turn. */
static const char *const s_shaken_lines[] = {
    "That was wobbly!",
    "My tummy is going round and round.",
    "Gently, please! I'm a sleepy capybara.",
    "Was that a wave? I like waves.",
};
#define SHAKEN_REST_MS 6000  /* no reaction again for this long */
#define PICKED_REST_MS 20000

static SemaphoreHandle_t s_start;      /* given when a tap or hold begins, or Pip was moved */
static volatile move_t s_moved;        /* the interaction is a movement */
static volatile bool s_holding;        /* finger is down after a long press */
static volatile bool s_held;           /* the interaction is a hold, not a tap */
static volatile bool s_busy;           /* recording or playing */
static volatile bool s_cancel;         /* touched since the last interaction began */
static volatile uint32_t s_worst_gap;  /* longest pause between UI ticks, ms */
static lv_timer_t *s_sleep_timer;
#if CONFIG_LUMIOS_SHOW_TRANSCRIPT
static lv_obj_t *s_transcript;
#endif

static void show(pet_state_t state)
{
    bsp_display_lock(-1);
    s_pet->set_state(state);
    bsp_display_unlock();
}

static void show_mouth(int percent)
{
    bsp_display_lock(-1);
    s_pet->set_mouth(percent);
    bsp_display_unlock();
}

static void fall_asleep(lv_timer_t *t)
{
    lv_timer_pause(t);
    if (!s_busy) {
        s_pet->set_state(PET_ASLEEP);
    }
}

static void ui_tick(lv_timer_t *t)
{
    static uint32_t last;
    uint32_t now = esp_timer_get_time() / 1000;
    if (last && now - last > s_worst_gap) {
        s_worst_gap = now - last;
    }
    last = now;
}

static void on_touch(lv_event_t *e)
{
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        s_cancel = true;
        if (!s_busy) {
            s_pet->set_state(PET_PEEKING);
            lv_timer_reset(s_sleep_timer);
            lv_timer_resume(s_sleep_timer);
        }
        break;
    case LV_EVENT_SHORT_CLICKED:
        if (!s_busy) {
            s_busy = true;
            s_held = false;
            xSemaphoreGive(s_start);
        }
        break;
    case LV_EVENT_LONG_PRESSED:
    case LV_EVENT_LONG_PRESSED_REPEAT: /* held since before Pip was free */
        if (!s_busy && !s_holding) {
            s_busy = true;
            s_holding = true;
            s_held = true;
            xSemaphoreGive(s_start);
        }
        break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
        s_holding = false;
        break;
    default:
        break;
    }
}

/* Short sounds that play at once: Pip's voice needs a second to start, and it cannot speak
 * while the recogniser works. It makes them once at startup. */
typedef enum { SOUND_HMM, SOUND_OOH, SOUND_WHOA, SOUNDS } sound_t;
#define SOUND_MAX (AUDIO_RATE * 3 / 2)
static struct {
    const char *text;
    int volume; /* percent of normal speech */
    int16_t *pcm;
    size_t size;
} s_sounds[SOUNDS] = {
    [SOUND_HMM] = {"Hmm...", 60},
    [SOUND_OOH] = {"Ooh!", 80},
    [SOUND_WHOA] = {"Whoa!", 100},
};
static sound_t s_sound;
static bool s_sounding;
static SemaphoreHandle_t s_sound_start, s_sound_end;

static void keep_sound(const int16_t *pcm, size_t count, void *ctx)
{
    int i = (intptr_t)ctx;
    size_t *size = &s_sounds[i].size;
    for (size_t k = 0; k < count && *size < SOUND_MAX; k++) {
        if (*size || abs(pcm[k]) > 200) { /* without the silence before it */
            s_sounds[i].pcm[(*size)++] = pcm[k] * s_sounds[i].volume / 100;
        }
    }
}

static void sound_task(void *arg)
{
    while (true) {
        xSemaphoreTake(s_sound_start, portMAX_DELAY);
        audio_play(s_sounds[s_sound].pcm, s_sounds[s_sound].size, NULL);
        xSemaphoreGive(s_sound_end);
    }
}

/* Without memory for them, Pip just leaves them out. */
static void sounds_init(void)
{
    s_sound_start = xSemaphoreCreateBinary();
    s_sound_end = xSemaphoreCreateBinary();
    if (!s_sound_start || !s_sound_end ||
        xTaskCreatePinnedToCoreWithCaps(sound_task, "sound", 4096, NULL, 12, NULL, 1, MALLOC_CAP_SPIRAM) != pdPASS) {
        return;
    }
    for (int i = 0; i < SOUNDS; i++) {
        s_sounds[i].pcm = heap_caps_malloc(SOUND_MAX * sizeof(int16_t), MALLOC_CAP_SPIRAM);
        if (s_sounds[i].pcm) {
            voice_say(s_sounds[i].text, keep_sound, (void *)(intptr_t)i);
            ESP_LOGI(TAG, "sound %d: %u ms", i, (unsigned)(s_sounds[i].size * 1000 / AUDIO_RATE));
        }
    }
}

static void sound(sound_t which)
{
    if (s_sounds[which].size && !s_sounding) {
        s_sounding = true;
        s_sound = which;
        xSemaphoreGive(s_sound_start);
    }
}

/* Before anything else is played or recorded. */
static void sound_wait(void)
{
    if (s_sounding) {
        xSemaphoreTake(s_sound_end, portMAX_DELAY);
        s_sounding = false;
    }
}

static pet_state_t s_speaking_face;

static void on_speech(const int16_t *pcm, size_t count, void *ctx)
{
    int64_t *first = ctx;
    if (*first == 0) {
        sound_wait();
        *first = esp_timer_get_time();
        show(s_speaking_face);
    }
    show_mouth(audio_level(pcm, count));
    audio_play(pcm, count, NULL); /* blocks, which paces the speech */
}

/* `face` is shown while speaking. Returns the time speech started, 0 if it did not. */
static int64_t say(const char *text, pet_state_t face)
{
    s_speaking_face = face;
    int64_t start = esp_timer_get_time(), first = 0;
    const char *result = voice_say(text, on_speech, &first);
    show_mouth(0);
    ESP_LOGI(TAG, "spoke: %s, first audio after %lld ms", result, first ? (first - start) / 1000 : -1);
    return first;
}

/* Whether `word` is one of the words in `text`, which are separated by spaces. */
static bool has_word(const char *text, const char *word)
{
    size_t len = strlen(word);
    for (const char *p = text; (p = strstr(p, word)); p += len) {
        if ((p == text || p[-1] == ' ') && (p[len] == ' ' || p[len] == '\0')) {
            return true;
        }
    }
    return false;
}

/* About PET_YAWN_MS long, like the movement. */
static void yawn(void)
{
    static int16_t pcm[YAWN_BLOCK];
    yawn_t sound = {0};
    show(PET_YAWNING);
    for (int i = 0; i < YAWN_BLOCKS; i++) {
        yawn_next(&sound, pcm);
        audio_play(pcm, YAWN_BLOCK, NULL); /* blocks, which paces it */
    }
    vTaskDelay(pdMS_TO_TICKS(PET_YAWN_MS - YAWN_BLOCKS * 20));
}

static void show_transcript(const char *text)
{
#if CONFIG_LUMIOS_SHOW_TRANSCRIPT
    ESP_LOGI(TAG, "heard: \"%s\"", text);
    bsp_display_lock(-1);
    lv_label_set_text(s_transcript, text);
    bsp_display_unlock();
#endif
}

typedef struct {
    stt_handle_t stt;
    stt_err_t err;
    unsigned lost; /* blocks the recogniser could not take */
    speech_gate_t *gate;
#if CONFIG_LUMIOS_SHOW_TRANSCRIPT
    uint16_t levels[LISTEN_MAX_MS / 20]; /* loudness only, to tune the speech gate */
    int blocks;
#endif
} listen_t;

static bool on_speech_heard(const int16_t *pcm, void *ctx)
{
    listen_t *l = ctx;
    l->err = stt_push(l->stt, pcm, AUDIO_BLOCK);
    if (l->err == STT_ERR_OVERRUN) {
        l->lost++;
        return true;
    }
    return l->err == STT_OK;
}

static bool on_sound(const int16_t *pcm, void *ctx)
{
    listen_t *l = ctx;
#if CONFIG_LUMIOS_SHOW_TRANSCRIPT
    if (l->blocks < LISTEN_MAX_MS / 20) {
        l->levels[l->blocks++] = speech_gate_level(pcm);
    }
#endif
    if (!s_holding && l->gate->remaining <= GATE_AFTER + 1 - TAIL_QUIET) {
        return false; /* released, and nobody is speaking */
    }
    return speech_gate_push(l->gate, pcm, on_speech_heard, l);
}

_Static_assert(GATE_BLOCK == AUDIO_BLOCK, "the gate takes whole microphone blocks");

/* Say the answer to what was heard, or the same words when offline. Wipes `text`. */
static void respond(char *text, size_t size, int64_t released)
{
    bool heard = text[0];
    pet_state_t face = heard && has_word(text, "love") ? PET_LOVE : PET_SPEAKING;
    const char *words = heard ? text : SORRY;
    bool surprised = !heard;
#if CONFIG_LUMIOS_CHAT
    static EXT_RAM_BSS_ATTR chat_reply_t reply;
    if (heard && chat_online()) {
        s_cancel = false; /* a touch while waiting means: never mind */
        chat_result_t result = chat_ask(text, &s_cancel, &reply, voice_prepare);
        if (result == CHAT_CANCELLED) {
            voice_cancel();
            memset(text, 0, size);
            return;
        }
        words = result == CHAT_OK ? reply.text : LOST;
        surprised = result == CHAT_OK && reply.surprised;
        face = result == CHAT_OK ? face : PET_SPEAKING;
    }
#endif
    if (surprised) {
        show(PET_SURPRISED); /* until the voice starts, about a second later */
    }
    int64_t speech = say(words, face);
    if (face == PET_LOVE) {
        vTaskDelay(pdMS_TO_TICKS(LOVE_MS));
    }
    memset(text, 0, size);
#if CONFIG_LUMIOS_CHAT
    memset(&reply, 0, sizeof(reply));
#endif
    ESP_LOGI(TAG, "release to speech: %lld ms", speech ? (speech - released) / 1000 : -1);
}

static char s_text[STT_TEXT_MAX];

#if CONFIG_LUMIOS_CHAT && CONFIG_LUMIOS_SHOW_TRANSCRIPT
/* `chat.sh --say` stands in for the microphone, to test a conversation. */
static volatile bool s_typed;

static void on_say(const char *text)
{
    if (!s_busy) {
        s_busy = true;
        s_typed = true;
        strlcpy(s_text, text, sizeof(s_text));
        xSemaphoreGive(s_start);
    }
}
#endif

/* On the motion sensor's task. A touch or an answer goes first. */
static void on_move(move_t move)
{
    static int64_t quiet_until[MOVE_SHAKEN + 1];
    int64_t now = esp_timer_get_time();
    bsp_display_lock(-1); /* touches are handled under it too */
    if (!s_busy && now > quiet_until[move]) {
        quiet_until[move] = now + (move == MOVE_SHAKEN ? SHAKEN_REST_MS : PICKED_REST_MS) * 1000LL;
        s_busy = true;
        s_moved = move;
        xSemaphoreGive(s_start);
    }
    bsp_display_unlock();
}

/* Being picked up is only a face and a sound, so that Pip can listen right after. */
static void react(move_t move)
{
    static unsigned line;
    show(PET_SURPRISED);
    sound(move == MOVE_SHAKEN ? SOUND_WHOA : SOUND_OOH);
    if (move == MOVE_SHAKEN) {
        say(s_shaken_lines[line++ % (sizeof(s_shaken_lines) / sizeof(s_shaken_lines[0]))], PET_SPEAKING);
    } else {
        vTaskDelay(pdMS_TO_TICKS(PICKED_MS));
    }
}

/* Listen while the face is held, then answer. False if it was only a slow tap. */
static bool talk(void)
{
    char *text = s_text;
    stt_config_t config = STT_CONFIG_DEFAULT();
    config.helper_core = 1; /* this task runs on core 0 */
    config.sram_block = s_fast;
    config.sram_bytes = FAST_BYTES;
    config.psram_block = s_big;
    config.psram_bytes = s_big_bytes;
    listen_t l = {.gate = heap_caps_calloc(1, sizeof(speech_gate_t), MALLOC_CAP_SPIRAM)};
    if (!l.gate) {
        ESP_LOGE(TAG, "no memory to listen");
        say(SORRY, PET_SPEAKING);
        return true;
    }
    int64_t t0 = esp_timer_get_time();
    stt_err_t err = stt_open(&config, &l.stt);
    if (err != STT_OK) {
        ESP_LOGE(TAG, "speech recognition unavailable: %s", stt_err_name(err));
        heap_caps_free(l.gate);
        say(SORRY, PET_SPEAKING);
        return true;
    }
    int64_t opened = esp_timer_get_time();
#if CONFIG_LUMIOS_SHOW_TRANSCRIPT
    bsp_display_lock(-1);
    lv_label_set_text(s_transcript, ""); /* it would cover the face */
    bsp_display_unlock();
#endif
    show(PET_LISTENING);
#if CONFIG_LUMIOS_CHAT
    chat_wake();
#endif
    size_t n = audio_listen(LISTEN_MAX_MS * (AUDIO_RATE / 1000), &s_holding, TAIL_BLOCKS, on_sound, &l);
    int64_t released = esp_timer_get_time();
    show(PET_THINKING);
    bool stray = !l.gate->heard && n < STRAY_MS * (AUDIO_RATE / 1000);
    if (l.gate->heard) {
        sound(SOUND_HMM);
    }
    int background = l.gate->floor;
    speech_gate_reset(l.gate); /* wipe the sound it holds */
    heap_caps_free(l.gate);
    memory_log("recogniser open");
    if (stray) {
        stt_close(l.stt);
        return false;
    }

    stt_stats_t st;
    err = stt_transcribe(l.stt, text, sizeof(s_text), &st);
    int64_t done = esp_timer_get_time();
    stt_close(l.stt);
    ESP_LOGI(TAG, "listened %u ms, speech %u ms, background %d (open %lld ms, lost %u blocks), recognised in %lld ms, words %u ms: %s, rms=%u peak=%u",
             (unsigned)(n * 1000 / AUDIO_RATE), (unsigned)st.audio_ms, background, (opened - t0) / 1000, l.lost, (done - released) / 1000,
             (unsigned)st.decode_ms, stt_err_name(err), (unsigned)st.audio_rms, (unsigned)st.audio_peak);
#if CONFIG_LUMIOS_SHOW_TRANSCRIPT
    printf("LEVELS");
    for (int i = 0; i < l.blocks; i++) {
        printf(" %u", l.levels[i]);
    }
    printf("\n");
#endif
    if (err != STT_OK) {
        text[0] = '\0';
    }
    show_transcript(text[0] ? text : "(nothing)");
    respond(text, sizeof(s_text), released);
    return true;
}

void app_main(void)
{
    s_start = xSemaphoreCreateBinary();
    if (!s_start || display_start() == NULL) {
        ESP_LOGE(TAG, "Startup failed");
        return;
    }

    /* LVGL is not thread safe: hold the lock for every call outside its callbacks. */
    ESP_ERROR_CHECK(bsp_display_lock(-1));
    lv_obj_t *screen = lv_screen_active();
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    s_pet->create(screen);
#if CONFIG_LUMIOS_SHOW_TRANSCRIPT
    s_transcript = lv_label_create(screen);
    lv_obj_set_width(s_transcript, 280);
    lv_obj_set_style_text_align(s_transcript, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_transcript, LV_ALIGN_TOP_MID, 0, 40);
    lv_label_set_text(s_transcript, "");
#endif
    s_sleep_timer = lv_timer_create(fall_asleep, PEEK_MS, NULL);
    lv_timer_pause(s_sleep_timer);
    lv_timer_create(ui_tick, TICK_MS, NULL);
    for (lv_indev_t *i = NULL; (i = lv_indev_get_next(i));) {
        lv_indev_set_long_press_time(i, HOLD_MS);
    }
    bsp_display_unlock();
    memory_log("display ready");

    ESP_ERROR_CHECK(audio_init());
    audio_set_volume(VOLUME);
    selftest_run(); /* mounts the memory card */
    s_fast = heap_caps_aligned_alloc(64, FAST_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    const stt_config_t config = STT_CONFIG_DEFAULT();
    uint32_t sram, largest;
    stt_memory_needed(&config, &sram, &largest, &s_big_bytes);
    s_big_bytes += 256; /* each part is rounded up */
    s_big = heap_caps_aligned_alloc(64, s_big_bytes, MALLOC_CAP_SPIRAM);
    if (!s_fast || !s_big) {
        ESP_LOGE(TAG, "no memory for speech");
        return;
    }
    if (!voice_init(s_fast, FAST_BYTES, s_big, s_big_bytes)) {
        ESP_LOGE(TAG, "%s has no voice", s_pet->name);
    } else {
        sounds_init();
    }
    memory_log("voice ready");

    bsp_display_lock(-1);
    lv_obj_add_event_cb(screen, on_touch, LV_EVENT_ALL, NULL);
    bsp_display_unlock();
#if CONFIG_LUMIOS_CHAT && CONFIG_LUMIOS_SHOW_TRANSCRIPT
    chat_start(on_say);
#elif CONFIG_LUMIOS_CHAT
    chat_start(NULL);
#endif
    motion_start(on_move);
    s_worst_gap = 0;
    ESP_LOGI(TAG, "%s is ready: tap to hear a line, hold to talk", s_pet->name);
    unsigned line = 0;
    int64_t asleep_since = -NAP_MS * 1000LL;

    while (true) {
        if (xSemaphoreTake(s_start, pdMS_TO_TICKS(10000)) != pdTRUE) {
            ESP_LOGI(TAG, "idle, worst UI gap %" PRIu32 " ms", s_worst_gap);
            s_worst_gap = 0;
#if CONFIG_LUMIOS_CHAT
            chat_tidy();
#endif
            continue;
        }
#if CONFIG_LUMIOS_CHAT && CONFIG_LUMIOS_SHOW_TRANSCRIPT
        if (s_typed) {
            s_typed = false;
            show(PET_THINKING);
            sound(SOUND_HMM);
            respond(s_text, sizeof(s_text), esp_timer_get_time());
        } else
#endif
        if (s_moved != MOVE_NONE) {
            react(s_moved);
            s_moved = MOVE_NONE;
        } else if (!s_held || !talk()) {
            if (esp_timer_get_time() - asleep_since > NAP_MS * 1000LL) {
                yawn();
            }
            say(s_lines[line++ % (sizeof(s_lines) / sizeof(s_lines[0]))], PET_SPEAKING);
        }
        sound_wait(); /* if nothing was said */
        ESP_LOGI(TAG, "worst UI gap %" PRIu32 " ms", s_worst_gap);
        s_worst_gap = 0;
        memory_log("after interaction");
        show(PET_ASLEEP);
        asleep_since = esp_timer_get_time();
        s_busy = false;
    }
}
