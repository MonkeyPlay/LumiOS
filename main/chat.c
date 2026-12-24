#include "chat.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cJSON.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#if CONFIG_LUMIOS_CHAT_WIFI
#include "claude.h"
#include "link.h"
#include "net.h"
#include "reply.h"
#endif

#define TURNS      3      /* remembered exchanges; the relay takes no more */
#define HEARD_MAX  401
#define ANSWER_MAX  4096                 /* a line over USB */
#define HELLO_US   (6 * 1000000LL)       /* offline this long after the last hello */
#define WAIT_MS    13000                 /* the relay gives up after 10 s */
#define SESSION_US (180 * 1000000LL)

static const char *TAG = "chat";

/* Only in RAM, and wiped when the session ends. */
static EXT_RAM_BSS_ATTR struct { char heard[HEARD_MAX], said[CHAT_TEXT_MAX]; } s_turns[TURNS];
static int s_count;
static int64_t s_last_turn;

static volatile int64_t s_hello;
static void (*s_on_say)(const char *);
static SemaphoreHandle_t s_answered, s_lock;
static uint32_t s_turn_id;               /* the answer being waited for, 0 for none */
static chat_reply_t s_reply;
static bool s_ok;
#if CONFIG_LUMIOS_CHAT_WIFI
static bool s_direct;                    /* straight to Claude, without the relay */
#endif

/* text = NULL: there is no answer. */
static void answered(uint32_t id, const char *text, const char *mood)
{
    bool ok = text && *text && strlen(text) < CHAT_TEXT_MAX;
    for (const char *p = text; ok && *p; p++) {
        ok = isprint((unsigned char)*p) && !strchr("<>{}[]\\|", *p);
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    /* An answer to an earlier or cancelled question is ignored. */
    if (s_turn_id && id == s_turn_id) {
        s_turn_id = 0;
        s_ok = ok;
        if (ok) {
            strcpy(s_reply.text, text);
            s_reply.surprised = mood && !strcmp(mood, "surprised");
        }
        xSemaphoreGive(s_answered);
    } else {
        ESP_LOGW(TAG, "ignored a late answer");
    }
    xSemaphoreGive(s_lock);
}

/* An answer line: {"turn_id":"42","text":"...","mood":"curious"} */
static void on_answer(const char *line)
{
    cJSON *json = cJSON_Parse(line);
    const char *id = cJSON_GetStringValue(cJSON_GetObjectItem(json, "turn_id"));
    answered(id ? strtoul(id, NULL, 10) : 0, cJSON_GetStringValue(cJSON_GetObjectItem(json, "text")),
             cJSON_GetStringValue(cJSON_GetObjectItem(json, "mood")));
    cJSON_Delete(json);
}

#if CONFIG_LUMIOS_CHAT_WIFI
/* What Claude wrote was not checked by the relay. */
static void on_claude(uint32_t id, char *text, const char *mood)
{
    answered(id, text && reply_clean(text, CHAT_TEXT_MAX - 1) ? text : NULL, mood);
}
#endif

static void on_line(char *line)
{
    if (!strcmp(line, "@HI")) {
        if (!chat_online()) {
            ESP_LOGI(TAG, "online");
        }
        s_hello = esp_timer_get_time();
    } else if (!strncmp(line, "@{", 2)) {
        on_answer(line + 1);
    } else if (!strncmp(line, "@SAY ", 5) && s_on_say) {
        s_on_say(line + 5);
    }
}

static void on_usb_line(char *line)
{
#if CONFIG_LUMIOS_CHAT_WIFI
    if (!strncmp(line, "@WIFI ", 6)) {
        net_set_up(line + 6);
        return;
    }
#endif
#if CONFIG_LUMIOS_CHAT_USB
    on_line(line);
#endif
}

/* The console has no driver, so reading never waits: USB holds back what does not fit. */
static void read_task(void *arg)
{
    static EXT_RAM_BSS_ATTR char line[ANSWER_MAX];
    size_t n = 0;
    bool skip = false;
    while (true) {
        char part[64];
        int got = read(STDIN_FILENO, part, sizeof(part));
        if (got <= 0) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        for (int i = 0; i < got; i++) {
            if (part[i] == '\n' || part[i] == '\r') {
                line[n] = '\0';
                if (n && !skip) {
                    on_usb_line(line);
                }
                memset(line, 0, n);
                n = 0;
                skip = false;
            } else if (n < sizeof(line) - 1) {
                line[n++] = part[i];
            } else {
                skip = true;
            }
        }
    }
}

void chat_start(void (*on_say)(const char *text))
{
    s_on_say = on_say;
    s_answered = xSemaphoreCreateBinary();
    s_lock = xSemaphoreCreateMutex();
    if (!s_answered || !s_lock || xTaskCreate(read_task, "chat", 5120, NULL, 3, NULL) != pdPASS) {
        ESP_LOGE(TAG, "could not start");
        return;
    }
#if CONFIG_LUMIOS_CHAT_WIFI
    if (net_start()) {
        s_direct = claude_start(on_claude);
        if (!s_direct) {
            link_start(on_line);
        }
    }
#endif
}

bool chat_online(void)
{
#if CONFIG_LUMIOS_CHAT_WIFI
    if (s_direct) {
        return claude_ready();
    }
#endif
    int64_t hello = s_hello;
    return hello && esp_timer_get_time() - hello < HELLO_US;
}

void chat_wake(void)
{
#if CONFIG_LUMIOS_CHAT_WIFI
    if (s_direct) {
        claude_wake();
    }
#endif
}

static void forget(void)
{
    memset(s_turns, 0, sizeof(s_turns));
    s_count = 0;
}

void chat_tidy(void)
{
    if (s_count && esp_timer_get_time() - s_last_turn > SESSION_US) {
        forget();
        ESP_LOGI(TAG, "conversation forgotten");
    }
}

static void remember(const char *heard, const char *said)
{
    if (s_count == TURNS) {
        memmove(&s_turns[0], &s_turns[1], sizeof(s_turns[0]) * (TURNS - 1));
        s_count--;
    }
    strlcpy(s_turns[s_count].heard, heard, HEARD_MAX);
    strlcpy(s_turns[s_count].said, said, CHAT_TEXT_MAX);
    s_count++;
    s_last_turn = esp_timer_get_time();
}

#if CONFIG_LUMIOS_CHAT_WIFI
static void add_message(cJSON *messages, const char *role, const char *content)
{
    cJSON *message = cJSON_CreateObject();
    cJSON_AddStringToObject(message, "role", role);
    cJSON_AddStringToObject(message, "content", content);
    cJSON_AddItemToArray(messages, message);
}

/* The same request as in relay/claude.py. */
static bool send_claude(uint32_t id, const char *heard)
{
    extern const char prompt[] asm("_binary_pip_txt_start");
    cJSON *json = cJSON_CreateObject();
    cJSON_AddStringToObject(json, "model", "claude-sonnet-5-6");
    cJSON_AddNumberToObject(json, "max_tokens", 2000);
    cJSON_AddStringToObject(json, "fallbacks", "default");
    cJSON_AddRawToObject(json, "output_config",
        "{\"effort\":\"low\",\"format\":{\"type\":\"json_schema\",\"schema\":{\"type\":\"object\",\"properties\":{"
        "\"text\":{\"type\":\"string\"},\"mood\":{\"type\":\"string\",\"enum\":[\"calm\",\"sleepy\",\"happy\",\"curious\",\"surprised\"]}},"
        "\"required\":[\"text\",\"mood\"],\"additionalProperties\":false}}}");
    cJSON_AddStringToObject(json, "system", prompt);
    cJSON *messages = cJSON_AddArrayToObject(json, "messages");
    for (int i = 0; i < s_count; i++) {
        add_message(messages, "user", s_turns[i].heard);
        cJSON *reply = cJSON_CreateObject();
        cJSON_AddStringToObject(reply, "text", s_turns[i].said);
        cJSON_AddStringToObject(reply, "mood", "calm");
        char *said = cJSON_PrintUnformatted(reply);
        cJSON_Delete(reply);
        add_message(messages, "assistant", said ? said : "");
        cJSON_free(said);
    }
    add_message(messages, "user", heard);
    char *body = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    bool sent = body && claude_ask(id, body);
    if (body) {
        memset(body, 0, strlen(body));
    }
    cJSON_free(body);
    return sent;
}
#endif

static bool send(uint32_t id, const char *heard)
{
#if CONFIG_LUMIOS_CHAT_WIFI
    if (s_direct) {
        return send_claude(id, heard);
    }
#endif
    char turn_id[12];
    snprintf(turn_id, sizeof(turn_id), "%lu", (unsigned long)id);
    cJSON *json = cJSON_CreateObject();
    cJSON_AddStringToObject(json, "turn_id", turn_id);
    cJSON_AddStringToObject(json, "character", "pip");
    cJSON_AddStringToObject(json, "text", heard);
    cJSON *history = cJSON_AddArrayToObject(json, "history");
    for (int i = 0; i < s_count; i++) {
        cJSON *turn = cJSON_CreateObject();
        cJSON_AddStringToObject(turn, "heard", s_turns[i].heard);
        cJSON_AddStringToObject(turn, "said", s_turns[i].said);
        cJSON_AddItemToArray(history, turn);
    }
    char *line = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (!line) {
        return false;
    }
    bool sent = false;
#if CONFIG_LUMIOS_CHAT_WIFI
    sent = link_send(line);
#endif
#if CONFIG_LUMIOS_CHAT_USB
    if (!sent) {
        printf("\n@LUMI %s\n", line);
        fflush(stdout);
        sent = true;
    }
#endif
    memset(line, 0, strlen(line));
    cJSON_free(line);
    return sent;
}

chat_result_t chat_ask(const char *text, volatile bool *cancel, chat_reply_t *reply, void (*meanwhile)(void))
{
    static uint32_t id;
    static EXT_RAM_BSS_ATTR char heard[HEARD_MAX];
    chat_tidy();
    strlcpy(heard, text, sizeof(heard));
    id = id ? id + 1 : 1 + esp_random() % 1000000000; /* not the ids from before a restart */

    xSemaphoreTake(s_lock, portMAX_DELAY);
    xSemaphoreTake(s_answered, 0);
    s_turn_id = id;
    s_ok = false;
    xSemaphoreGive(s_lock);

    int64_t start = esp_timer_get_time();
    bool answered = false;
    if (send(id, heard)) {
        meanwhile();
        for (int ms = 0; ms < WAIT_MS && !answered && !*cancel && chat_online(); ms += 50) {
            answered = xSemaphoreTake(s_answered, pdMS_TO_TICKS(50)) == pdTRUE;
        }
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_turn_id = 0;
    chat_result_t result = answered && s_ok ? CHAT_OK : *cancel ? CHAT_CANCELLED : CHAT_FAILED;
    if (result == CHAT_OK) {
        *reply = s_reply;
        remember(heard, reply->text);
    }
    memset(&s_reply, 0, sizeof(s_reply));
    xSemaphoreGive(s_lock);
    memset(heard, 0, sizeof(heard));
    ESP_LOGI(TAG, "%s after %lld ms", result == CHAT_OK ? "answered" : result == CHAT_CANCELLED ? "cancelled" : "no answer",
             (esp_timer_get_time() - start) / 1000);
    return result;
}
