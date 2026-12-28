/* Hold the face and speak, release, and Pip repeats the words in its own voice. A tap
 * makes Pip say a line. Nothing is stored or sent, except in a developer build while the
 * relay runs on the connected computer: then Pip sends it the words and says the answer. */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "audio.h"
#include "bsp/esp-bsp.h"
#include "chat.h"
#include "deep_sleep.h"
#include "display.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "motion.h"
#include "nap.h"
#include "battery.h"
#include "net.h"
#include "pet.h"
#include "power.h"
#include "selftest.h"
#include "sounds.h"
#include "speech_gate.h"
#include "stt.h"
#include "video.h"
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
#define BATTERY_MS  2000  /* how often the battery display is brought up to date */
#define DIM         20    /* percent, when nobody uses Pip; see nap.h for the times */
#define NUDGES      2    /* times Pip goes on by itself when nobody answers */
#define NUDGE_MS    8000 /* after this long */
#define STRAY_MS    600 /* a hold this short without words was meant as a tap */
#define SORRY       "Hmm? Can you say that again?"
#define LOW_BATTERY "I'm getting so sleepy. Can a grown-up plug me in?"
#define NAP_LINE    "I'm going to take a little nap. Tap me to wake me up."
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
    "Who is it?",
    "I'm River! Do you want to play?",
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
    "I found a smooth, round stone. It is my favorite.",
    "My friend Bo is a tiny bird. He rides on my back!",
    "Tilly the turtle is late again. She walks so slowly!",
    "Fig the frog told me a joke. I forgot the end!",
    "I tried on a hat today. It fell over my eyes!",
    "Shall we dance? Nice and slow, please.",
    "Last night I counted stars. I fell asleep at four.",
    "Rain on my nose feels so funny!",
    "I have a new sticker. It is a shiny little star!",
};

/* After "Whoa!", in turn. */
static const char *const s_shaken_lines[] = {
    "That was wobbly!",
    "My tummy is going round and round.",
    "Gently, please! I'm a sleepy capybara.",
    "Was that a wave? I like waves.",
};
#define SHAKEN_REST_MS 6000  /* no reaction again for this long */
#define PICKED_REST_MS 4000

static SemaphoreHandle_t s_start;      /* given when a tap or hold begins, or Pip was moved */
static volatile move_t s_moved;        /* the interaction is a movement */
static volatile bool s_holding;        /* finger is down after a long press */
static volatile bool s_held;           /* the interaction is a hold, not a tap */
static volatile bool s_touching;       /* finger is down */
static volatile nap_stage_t s_nap;     /* the interaction is NAP_GOODBYE or NAP_DEEP, else 0 */
static bool s_plugged = true;          /* until the power chip says otherwise */
static int s_nudges;                   /* times Pip may still go on by itself */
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

static void show_still(bool still)
{
    bsp_display_lock(-1);
    s_pet->set_still(still);
    bsp_display_unlock();
}

static void fall_asleep(lv_timer_t *t)
{
    lv_timer_pause(t);
    if (!s_busy) {
        s_pet->set_state(PET_ASLEEP);
    }
}

/* The screen fades down slowly, and is bright again at once. On battery, Pip then says that
 * it takes a nap, the screen goes off, and at last Pip goes into deep sleep. */
static void nap_tick(uint32_t now)
{
    static nap_t nap;
    static int level = 100;
#if CONFIG_LUMIOS_NAP_TEST
    s_plugged = false;
#endif
    nap_stage_t stage = nap_step(&nap, now, s_touching || (s_busy && !s_nap), s_plugged);
    bool dark = stage >= NAP_DARK && s_nap != NAP_GOODBYE; /* not while it still speaks */
    int low = dark ? 0 : DIM;
    int want = stage == NAP_BRIGHT ? 100 : level > low ? level - 2 : low;
    if (want != level) {
        if (level == 0) {
            display_on(true);
        }
        level = want;
        bsp_display_brightness_set(level);
        if (level == 0) {
            display_on(false);
            ESP_LOGI(TAG, "screen off");
        }
    }
    if (!s_busy && (stage == NAP_GOODBYE || (stage == NAP_DEEP && level == 0))) {
        s_busy = true;
        s_nap = stage;
        xSemaphoreGive(s_start);
    }
}

static void battery_tick(lv_timer_t *t)
{
    static bool low; /* until it is plugged in: the voltage goes up and down with the load */
    power_t p;
    bool ok = power_read(&p);
    s_plugged = !ok || p.usb || !p.battery;
    if (ok) {
        low = p.battery && !p.usb && (low || battery_level(p.percent, p.millivolts));
        s_pet->set_battery(p.battery ? p.percent : -1, p.charging, low);
    }
}

static void ui_tick(lv_timer_t *t)
{
    static uint32_t last;
    uint32_t now = esp_timer_get_time() / 1000;
    nap_tick(now);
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
        s_touching = true;
        if (!s_busy) {
            s_pet->set_state(PET_PEEKING);
            lv_timer_reset(s_sleep_timer);
            lv_timer_resume(s_sleep_timer);
        }
        nap_tick(esp_timer_get_time() / 1000); /* the screen must be on before Pip listens */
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
        s_touching = false;
        break;
    default:
        break;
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

/* Listening runs on its own task, so that recognising can start at a pause while the
 * microphone is still on. What the gate passes waits in s_heard. */
#define HEARD_BYTES (2 * AUDIO_RATE * sizeof(int16_t))
static StreamBufferHandle_t s_heard;
static EXT_RAM_BSS_ATTR uint8_t s_heard_space[HEARD_BYTES + 1];
static SemaphoreHandle_t s_listen, s_listened;

typedef struct {
    speech_gate_t gate;
    unsigned lost;          /* blocks that found no room */
    size_t samples;         /* listened to, with silence */
    int64_t released;
    volatile bool pause;    /* something was said, and now it is quiet */
    volatile bool more;     /* more was said: what is being recognised is not all */
    volatile bool full;     /* the recogniser takes no more */
    volatile bool done;     /* the microphone is off */
#if CONFIG_LUMIOS_SHOW_TRANSCRIPT
    uint16_t levels[LISTEN_MAX_MS / 20]; /* loudness only, to tune the speech gate */
    int blocks;
#endif
} listen_t;
static EXT_RAM_BSS_ATTR listen_t s_l;

static bool on_speech_heard(const int16_t *pcm, void *ctx)
{
    listen_t *l = ctx;
    const size_t size = AUDIO_BLOCK * sizeof(int16_t);
    if (xStreamBufferSpacesAvailable(s_heard) < size) {
        l->lost++;
    } else {
        xStreamBufferSend(s_heard, pcm, size, 0);
        l->more = true; /* after sending, see recognise() */
    }
    return true;
}

static bool on_sound(const int16_t *pcm, void *ctx)
{
    listen_t *l = ctx;
#if CONFIG_LUMIOS_SHOW_TRANSCRIPT
    if (l->blocks < LISTEN_MAX_MS / 20) {
        l->levels[l->blocks++] = speech_gate_level(pcm);
    }
#endif
    if (l->full || (!s_holding && l->gate.remaining <= GATE_AFTER + 1 - TAIL_QUIET)) {
        return false; /* released, and nobody is speaking */
    }
    speech_gate_push(&l->gate, pcm, on_speech_heard, l);
    l->pause = l->gate.heard && l->gate.remaining == 0;
    return true;
}

static void listen_task(void *arg)
{
    while (true) {
        xSemaphoreTake(s_listen, portMAX_DELAY);
        listen_t *l = &s_l;
        show(PET_LISTENING);
        l->samples = audio_listen(LISTEN_MAX_MS * (AUDIO_RATE / 1000), &s_holding, TAIL_BLOCKS, on_sound, l);
        l->released = esp_timer_get_time();
        show(PET_THINKING);
        if (l->gate.heard) {
            sound_waiting();
        }
        l->done = true;
        xSemaphoreGive(s_listened);
    }
}

static bool listen_init(void)
{
    static StaticStreamBuffer_t buffer;
    s_heard = xStreamBufferCreateStatic(sizeof(s_heard_space), 1, s_heard_space, &buffer);
    s_listen = xSemaphoreCreateBinary();
    s_listened = xSemaphoreCreateBinary();
    return s_heard && s_listen && s_listened &&
           xTaskCreatePinnedToCoreWithCaps(listen_task, "listen", 6144, NULL, 6, NULL, 0, MALLOC_CAP_SPIRAM) == pdPASS;
}

/* Recognise what is heard until the microphone is off. Starts at every pause, and again if
 * more is said. Gives the number of starts. */
static stt_err_t recognise(stt_handle_t stt, listen_t *l, char *text, size_t size, stt_stats_t *st, int *tries)
{
    static int16_t block[AUDIO_BLOCK];
    stt_err_t err = STT_OK;
    bool complete = true; /* `text` is all that was heard */
    bool still = false;
    text[0] = '\0';
    while (err == STT_OK) {
        bool done = l->done; /* read before s_heard, or the last sound could be missed */
        if (!l->full && xStreamBufferReceive(s_heard, block, sizeof(block), pdMS_TO_TICKS(10))) {
            complete = false;
            if (still) {
                show_still(still = false);
            }
            while ((err = stt_push(stt, block, AUDIO_BLOCK)) == STT_ERR_OVERRUN) {
                vTaskDelay(pdMS_TO_TICKS(10)); /* it works through what waited in s_heard */
            }
            if (err == STT_ERR_FULL) {
                l->full = true;
                err = STT_OK;
            }
        } else if (complete && done) {
            break;
        } else if (!complete && (done || l->pause || l->full)) {
            l->more = false;
            if (!l->full && !xStreamBufferIsEmpty(s_heard)) {
                continue;
            }
            static const volatile bool never;
            (*tries)++;
            show_still(still = true);
            err = stt_try(stt, text, size, st, l->full ? &never : &l->more);
            complete = err == STT_OK;
            err = err == STT_ERR_CANCELLED ? STT_OK : err;
        } else if (l->full) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    memset(block, 0, sizeof(block));
    return err;
}

_Static_assert(GATE_BLOCK == AUDIO_BLOCK, "the gate takes whole microphone blocks");

#if CONFIG_LUMIOS_CHAT
/* The child wants no more questions now. */
static bool is_goodbye(const char *text)
{
    static const char *const words[] = {"night", "goodnight", "bye", "goodbye", "sleep", "stop"};
    for (int i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        if (has_word(text, words[i])) {
            return true;
        }
    }
    return false;
}
#endif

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
        s_nudges = result == CHAT_OK && !is_goodbye(text) ? NUDGES : 0;
        words = result == CHAT_OK ? reply.text : LOST;
        surprised = result == CHAT_OK && reply.surprised;
        face = result == CHAT_OK ? face : PET_SPEAKING;
    }
#endif
    int64_t speech = sound_opener(&words, show_mouth) ? esp_timer_get_time() : 0;
    if (surprised) {
        show(PET_SURPRISED); /* until the voice starts, about a second later */
    } else if (speech) {
        show(face);
    }
    if (*words) {
        int64_t first = say(words, face);
        speech = speech ? speech : first;
    } else {
        voice_cancel();
        sound_wait();
    }
    if (face == PET_LOVE) {
        vTaskDelay(pdMS_TO_TICKS(LOVE_MS));
    }
    memset(text, 0, size);
#if CONFIG_LUMIOS_CHAT
    memset(&reply, 0, sizeof(reply));
#endif
    ESP_LOGI(TAG, "release to speech: %lld ms", speech ? (speech - released) / 1000 : -1);
}

#if CONFIG_LUMIOS_CHAT
/* Nobody answered: Pip goes on by itself. Silent if that fails or the face is touched. */
static void nudge(void)
{
    static EXT_RAM_BSS_ATTR chat_reply_t reply;
    s_nudges--;
    if (chat_online() && chat_ask(CHAT_QUIET, &s_cancel, &reply, voice_prepare) == CHAT_OK) {
        const char *words = reply.text;
        if (sound_opener(&words, show_mouth)) {
            show(PET_SPEAKING);
        }
        if (*words) {
            say(words, PET_SPEAKING);
        }
    } else {
        s_nudges = 0;
    }
    voice_cancel(); /* if nothing was said */
    memset(&reply, 0, sizeof(reply));
}

/* Unless the child is just touching the face. */
static bool may_nudge(void)
{
    bsp_display_lock(-1); /* touches are handled under it too */
    bool ok = s_nudges && !s_busy && !s_touching;
    if (ok) {
        s_busy = true;
        s_cancel = false;
    }
    bsp_display_unlock();
    return ok;
}
#endif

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
    sound(move == MOVE_SHAKEN ? SOUND_WHOA : SOUND_HMM); /* first, as the face takes a moment */
    show(PET_SURPRISED);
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
    int64_t t0 = esp_timer_get_time();
    stt_handle_t stt;
    stt_err_t err = stt_open(&config, &stt);
    if (err != STT_OK) {
        ESP_LOGE(TAG, "speech recognition unavailable: %s", stt_err_name(err));
        say(SORRY, PET_SPEAKING);
        return true;
    }
    int64_t opened = esp_timer_get_time();
#if CONFIG_LUMIOS_SHOW_TRANSCRIPT
    bsp_display_lock(-1);
    lv_label_set_text(s_transcript, ""); /* it would cover the face */
    bsp_display_unlock();
#endif
    listen_t *l = &s_l;
    memset(l, 0, sizeof(*l));
    xSemaphoreGive(s_listen);
#if CONFIG_LUMIOS_CHAT
    chat_wake();
#endif
    stt_stats_t st = {0};
    int tries = 0;
    err = recognise(stt, l, text, sizeof(s_text), &st, &tries);
    l->full = true; /* after an error: stop listening */
    xSemaphoreTake(s_listened, portMAX_DELAY);
    int64_t done = esp_timer_get_time(), released = l->released;
    memory_log("recogniser open");
    stt_close(stt);
    bool stray = !l->gate.heard && l->samples < STRAY_MS * (AUDIO_RATE / 1000);
    if (!stray) {
        ESP_LOGI(TAG, "listened %u ms, speech %u ms, background %d (open %lld ms, lost %u blocks), recognised %lld ms after release in %d tries, last %u ms, words %u ms: %s, rms=%u peak=%u",
                 (unsigned)(l->samples * 1000 / AUDIO_RATE), (unsigned)st.audio_ms, l->gate.floor, (opened - t0) / 1000, l->lost, (done - released) / 1000,
                 tries, (unsigned)st.transcribe_ms, (unsigned)st.decode_ms, stt_err_name(err), (unsigned)st.audio_rms, (unsigned)st.audio_peak);
#if CONFIG_LUMIOS_SHOW_TRANSCRIPT
        printf("LEVELS");
        for (int i = 0; i < l->blocks; i++) {
            printf(" %u", l->levels[i]);
        }
        printf("\n");
#endif
    }
    memset(l, 0, sizeof(*l)); /* wipe the sound that was held */
    xStreamBufferReset(s_heard);
    memset(s_heard_space, 0, sizeof(s_heard_space));
    if (stray) {
        return false;
    }
    if (err != STT_OK) {
        text[0] = '\0';
    }
    show_transcript(text[0] ? text : "(nothing)");
    respond(text, sizeof(s_text), released);
    return true;
}

#if CONFIG_LUMIOS_VIDEO_TEST
#define FILM_DIR BSP_SD_MOUNT_POINT "/video"
#define FILM     FILM_DIR "/test.avi"

static void stop_film(void *arg)
{
    s_cancel = true;
}

/* How many pieces for the screen driver fit into the internal RAM while nothing is drawn. */
static int pieces(void)
{
    void *p[4];
    int n = 0;
    bsp_display_lock(-1);
    while (n < 4 && (p[n] = heap_caps_aligned_alloc(64, 8192, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA))) {
        n++;
    }
    for (int i = 0; i < n; i++) {
        heap_caps_free(p[i]);
    }
    bsp_display_unlock();
    return n;
}

/* Then checks that listening still gets its memory. */
static void film(void)
{
    s_cancel = false; /* from now on, a touch stops it */
    ESP_LOGI(TAG, "before the film: %d pieces fit", pieces());
    const char *result = video_play(FILM, s_fast, FAST_BYTES, s_big, s_big_bytes, &s_cancel);
    ESP_LOGI(TAG, "film: %s%s", result, s_cancel ? ", stopped by a touch" : "");
    memory_log("after the film");
    vTaskDelay(pdMS_TO_TICKS(500));
    ESP_LOGI(TAG, "after the film: %d pieces fit", pieces());
    stt_config_t config = STT_CONFIG_DEFAULT();
    config.helper_core = 1;
    config.sram_block = s_fast;
    config.sram_bytes = FAST_BYTES;
    config.psram_block = s_big;
    config.psram_bytes = s_big_bytes;
    stt_handle_t stt;
    stt_err_t err = stt_open(&config, &stt);
    ESP_LOGI(TAG, "recogniser after the film: %s", stt_err_name(err));
    if (err == STT_OK) {
        stt_close(stt);
    }
}
#endif

/* Before the screen goes off, or before everything does. */
static void nap(nap_stage_t stage)
{
    if (stage == NAP_GOODBYE) {
        yawn();
        say(NAP_LINE, PET_SPEAKING);
        show(PET_ASLEEP);
        return;
    }
    ESP_LOGI(TAG, "deep sleep");
    sound_wait();
#if CONFIG_LUMIOS_CHAT_WIFI
    net_stop();
#endif
    bsp_display_lock(-1); /* for good, see display_shut_down() */
    motion_shut_down();
    audio_shut_down();
    display_shut_down();
    deep_sleep();
}

void app_main(void)
{
    const bool woken = deep_sleep_woken();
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
#if CONFIG_LUMIOS_VIDEO_TEST
    mkdir(FILM_DIR, 0777);
    video_receive(FILM, s_fast, FAST_BYTES);
#endif
    if (!listen_init()) {
        ESP_LOGE(TAG, "no memory to listen");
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
    power_start();
    bsp_display_lock(-1);
    lv_timer_ready(lv_timer_create(battery_tick, BATTERY_MS, NULL));
    bsp_display_unlock();
    s_worst_gap = 0;
    ESP_LOGI(TAG, "%s is ready: tap to hear a line, hold to talk", s_pet->name);
#if CONFIG_LUMIOS_VIDEO_TEST
    vTaskDelay(pdMS_TO_TICKS(6000)); /* connecting to Wi-Fi takes a second of core 0 */
    s_busy = true;
    const esp_timer_create_args_t touch = {.callback = stop_film, .name = "stop"};
    esp_timer_handle_t timer;
    ESP_ERROR_CHECK(esp_timer_create(&touch, &timer));
    for (int i = 0; i < 6; i++) { /* without a tap, each stopped after 3 s */
        ESP_ERROR_CHECK(esp_timer_start_once(timer, 3000000));
        film();
        esp_timer_stop(timer); /* if a touch was quicker */
    }
    esp_timer_delete(timer);
    show(PET_ASLEEP);
    s_busy = false;
    ESP_LOGI(TAG, "film test done");
#endif
    static RTC_DATA_ATTR unsigned line; /* goes on where it was before deep sleep */
    int64_t asleep_since = -NAP_MS * 1000LL;
    if (woken) { /* as if tapped: Pip yawns and says a line */
        bsp_display_lock(-1);
        if (!s_busy) {
            s_busy = true;
            s_held = false;
            xSemaphoreGive(s_start);
        }
        bsp_display_unlock();
    }

    while (true) {
        bool touched = xSemaphoreTake(s_start, pdMS_TO_TICKS(s_nudges ? NUDGE_MS : 10000)) == pdTRUE;
#if CONFIG_LUMIOS_CHAT
        bool nudged = !touched && may_nudge();
#else
        const bool nudged = false;
#endif
        if (!touched && !nudged) {
            ESP_LOGI(TAG, "idle, worst UI gap %" PRIu32 " ms", s_worst_gap);
            s_worst_gap = 0;
#if CONFIG_LUMIOS_CHAT
            chat_tidy();
#endif
            continue;
        }
        if (touched && s_nap) {
            nap(s_nap);
            bsp_display_lock(-1);
            s_nap = 0;
            s_busy = false;
            bsp_display_unlock();
            continue;
        }
#if CONFIG_LUMIOS_CHAT
        if (nudged) {
            nudge();
        } else
#endif
#if CONFIG_LUMIOS_CHAT && CONFIG_LUMIOS_SHOW_TRANSCRIPT
        if (s_typed) {
            s_typed = false;
            show(PET_THINKING);
            sound_waiting();
            respond(s_text, sizeof(s_text), esp_timer_get_time());
        } else
#endif
        if (s_moved != MOVE_NONE) {
            react(s_moved);
            s_moved = MOVE_NONE;
#if CONFIG_LUMIOS_VIDEO_TEST
        } else if (!s_held) {
            film();
#endif
        } else if (s_nudges = 0, !s_held || !talk()) {
            if (esp_timer_get_time() - asleep_since > NAP_MS * 1000LL) {
                yawn();
            }
            say(s_lines[line++ % (sizeof(s_lines) / sizeof(s_lines[0]))], PET_SPEAKING);
        }
        sound_wait(); /* if nothing was said */
        if (power_low()) { /* now, as somebody is there to hear it */
            s_nudges = 0;
            yawn();
            say(LOW_BATTERY, PET_SPEAKING);
        }
        ESP_LOGI(TAG, "worst UI gap %" PRIu32 " ms", s_worst_gap);
        s_worst_gap = 0;
        memory_log("after interaction");
        show(s_nudges ? PET_PEEKING : PET_ASLEEP); /* one eye open: waiting for an answer */
        asleep_since = esp_timer_get_time();
        s_busy = false;
    }
}
