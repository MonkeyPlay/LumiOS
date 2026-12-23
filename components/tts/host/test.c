/* Checks for tts.c on the Mac. Run from components/tts. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "port_host.h"
#include "tts.h"

#define VOICE "voice/voice.bin"

static int s_failed;
#define CHECK(ok) do { if (!(ok)) { printf("FAIL line %d: %s\n", __LINE__, #ok); s_failed++; } } while (0)

typedef struct {
    int16_t pcm[TTS_RATE * 120];
    size_t count, stop_after;
    int short_blocks;
} take_t;

static take_t s_a, s_b;

static bool collect(const int16_t *pcm, size_t count, void *ctx)
{
    take_t *t = ctx;
    if (count > TTS_BLOCK || t->short_blocks) {
        t->short_blocks = 99; /* only the last block may be short */
    }
    if (count < TTS_BLOCK) {
        t->short_blocks++;
    }
    if (t->count + count > sizeof(t->pcm) / 2) {
        return false;
    }
    memcpy(t->pcm + t->count, pcm, count * 2);
    t->count += count;
    return !t->stop_after || t->count < t->stop_after;
}

static tts_result_t say(tts_t *tts, take_t *t, const char *text, int pitch, int speed, size_t stop_after)
{
    t->count = 0;
    t->short_blocks = 0;
    t->stop_after = stop_after;
    tts_result_t r = tts_speak(tts, text, pitch, speed, collect, t);
    CHECK(t->short_blocks <= 1);
    return r;
}

static bool same(const take_t *a, const take_t *b)
{
    return a->count == b->count && memcmp(a->pcm, b->pcm, a->count * 2) == 0;
}

static void same_speech(tts_t *tts, const char *text, const char *as)
{
    tts_result_t a = say(tts, &s_a, text, 100, 100, 0), b = say(tts, &s_b, as, 100, 100, 0);
    if (a != TTS_OK || b != TTS_OK || !same(&s_a, &s_b)) {
        printf("FAIL: \"%s\" is not spoken like \"%s\" (%s, %s, %zu, %zu samples)\n", text, as,
               tts_result_name(a), tts_result_name(b), s_a.count, s_b.count);
        s_failed++;
    }
}

static void write_file(const char *path, const char *data, size_t size)
{
    FILE *f = fopen(path, "wb");
    fwrite(data, 1, size, f);
    fclose(f);
}

int main(int argc, char **argv)
{
    const char *tmp = argv[1]; /* scratch file for damaged voices */
    int rounds = argc > 2 ? atoi(argv[2]) : 200;
    tts_t *tts;

    /* Opening */
    CHECK(tts_open(TTS_VOICE_FILE, "voice/none.bin", &tts) == TTS_ERR_NO_VOICE && !tts);
    CHECK(tts_open(TTS_VOICE_PARTITION, "voice", &tts) == TTS_ERR_NO_VOICE && !tts);
    CHECK(tts_open(TTS_VOICE_FILE, NULL, &tts) == TTS_ERR_ARG);
    CHECK(tts_open(TTS_VOICE_FILE, VOICE, NULL) == TTS_ERR_ARG);
    CHECK(tts_open((tts_voice_source_t)9, VOICE, &tts) == TTS_ERR_ARG);
    CHECK(host_live_blocks == 0);

    /* Memory running out: 1 handle, 2 voice, 3 file buffer (optional), 4 engine */
    for (int n = 1; n <= 4; n++) {
        host_fail_alloc = n;
        tts_result_t r = tts_open(TTS_VOICE_FILE, VOICE, &tts);
        CHECK(r == (n == 3 ? TTS_OK : TTS_ERR_NO_MEM));
        tts_close(tts);
        CHECK(host_live_blocks == 0 && host_live_bytes == 0);
        host_fail_alloc = 0;
    }

    /* Damaged voices, from a file and from a partition */
    static char voice[2000000];
    FILE *f = fopen(VOICE, "rb");
    size_t size = fread(voice, 1, sizeof(voice), f);
    fclose(f);
    struct { size_t size, flip; } damage[] = {
        {0, 0}, {10, 0}, {20, 0}, {size / 2, 0}, {size - 1, 0},
        {size, 0}, {size, 9}, {size, 13}, {size, 17}, {size, 25}, {size, 700000}, {size, size - 1},
    };
    for (size_t i = 0; i < sizeof(damage) / sizeof(damage[0]); i++) {
        voice[damage[i].flip] ^= 0x40;
        write_file(tmp, voice, damage[i].size);
        voice[damage[i].flip] ^= 0x40;
        host_partition_file = tmp;
        CHECK(tts_open(TTS_VOICE_FILE, tmp, &tts) == TTS_ERR_BAD_VOICE && !tts);
        CHECK(tts_open(TTS_VOICE_PARTITION, "voice", &tts) == TTS_ERR_BAD_VOICE && !tts);
        CHECK(host_live_blocks == 0);
    }

    /* Both sources give the same speech */
    host_partition_file = VOICE;
    CHECK(tts_open(TTS_VOICE_PARTITION, "voice", &tts) == TTS_OK);
    CHECK(say(tts, &s_a, "Hello there.", 100, 100, 0) == TTS_OK);
    printf("memory, voice in flash: %zu bytes\n", host_live_bytes);
    tts_close(tts);
    CHECK(host_live_blocks == 0);
    CHECK(tts_open(TTS_VOICE_FILE, VOICE, &tts) == TTS_OK);
    CHECK(say(tts, &s_b, "Hello there.", 100, 100, 0) == TTS_OK);
    printf("memory, voice from file: %zu bytes, peak %zu\n", host_live_bytes, host_peak_bytes);
    CHECK(s_a.count > TTS_RATE / 2 && same(&s_a, &s_b));

    /* Arguments and text limits */
    char longest[TTS_MAX_TEXT + 2];
    memset(longest, 'a', sizeof(longest));
    longest[TTS_MAX_TEXT + 1] = '\0';
    CHECK(say(tts, &s_a, longest, 100, 100, 0) == TTS_ERR_TEXT);
    for (int i = 0; i < TTS_MAX_TEXT; i++) {
        longest[i] = "sleepy "[i % 7];
    }
    longest[TTS_MAX_TEXT] = '\0';
    CHECK(say(tts, &s_a, longest, 100, 100, 0) == TTS_OK && s_a.count > TTS_RATE * 10);
    CHECK(say(tts, &s_a, "", 100, 100, 0) == TTS_ERR_TEXT);
    CHECK(say(tts, &s_a, " \n<>?! \xF0\x9F\x8D\x93", 100, 100, 0) == TTS_ERR_TEXT);
    CHECK(say(tts, &s_a, "Hi", 49, 100, 0) == TTS_ERR_ARG);
    CHECK(say(tts, &s_a, "Hi", 100, 201, 0) == TTS_ERR_ARG);
    CHECK(tts_speak(NULL, "Hi", 100, 100, collect, &s_a) == TTS_ERR_ARG);
    CHECK(tts_speak(tts, "Hi", 100, 100, NULL, NULL) == TTS_ERR_ARG);

    /* Markup is never obeyed: it sounds like the same words without brackets */
    same_speech(tts, "Hi <speed level=\"400\">there Pip.", "Hi speed level=\"400\" there Pip.");
    same_speech(tts, "Hi \xC0\xBCpitch level='200'\xC0\xBE there.", "Hi pitch level='200' there.");
    same_speech(tts, "<genfile file=\"/tmp/x.wav\">boo</genfile>", "genfile file=\"/tmp/x.wav\" boo /genfile");
    same_speech(tts, "One\x01\x1B two", "One two");
    same_speech(tts, "I\xE2\x80\x99m a caf\xC3\xA9 \xE2\x80\x9C" "cat\xE2\x80\x9D \xF0\x9F\x8D\x93", "I'm a cafe \"cat\"");
    same_speech(tts, "*yawns* I'm sleepy.", "yawns I'm sleepy.");

    /* Stopping early leaves nothing behind, and settings do not stick */
    CHECK(say(tts, &s_a, "Good night, little one.", 100, 100, 0) == TTS_OK);
    for (size_t stop = 1; stop < TTS_RATE * 3; stop += 4999) {
        CHECK(say(tts, &s_b, "This is a much longer sentence. It has two parts, and we stop it.", 150, 60, stop) == TTS_STOPPED);
        CHECK(s_b.count < stop + TTS_BLOCK);
        CHECK(say(tts, &s_b, "Good night, little one.", 100, 100, 0) == TTS_OK);
        CHECK(same(&s_a, &s_b));
    }

    /* Random input, including broken UTF-8 */
    srand(1);
    int spoken = 0;
    for (int i = 0; i < rounds; i++) {
        char text[TTS_MAX_TEXT + 1];
        int n = rand() % TTS_MAX_TEXT;
        const char *set = i % 3 == 0 ? NULL : i % 3 == 1 ? "aeiourstln ,.'<>/=\"-0123456789" : "0123456789:.,-/$%@+=&";
        for (int k = 0; k < n; k++) {
            text[k] = set ? set[rand() % strlen(set)] : (char)(1 + rand() % 255);
        }
        text[n] = '\0';
        tts_result_t r = say(tts, &s_b, text, 50 + rand() % 151, 50 + rand() % 151, TTS_RATE * 100);
        if (r == TTS_ERR_ENGINE) {
            printf("FAIL: engine error on random text %d\n", i);
            s_failed++;
        }
        spoken += r == TTS_OK;
    }
    CHECK(say(tts, &s_b, "Good night, little one.", 100, 100, 0) == TTS_OK && same(&s_a, &s_b));
    printf("random texts: %d, spoken to the end: %d\n", rounds, spoken);

    tts_close(tts);
    tts_close(NULL);
    CHECK(host_live_blocks == 0 && host_live_bytes == 0);
    printf(s_failed ? "%d checks FAILED\n" : "all checks passed\n", s_failed);
    return s_failed != 0;
}
