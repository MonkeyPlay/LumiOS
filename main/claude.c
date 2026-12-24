#include "claude.h"

#include <string.h>

#include "cJSON.h"
#include "esp_attr.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "net.h"

#define HOST       "https://api.anthropic.com"
#define TIMEOUT_MS 10000
#define FRESH_US   (45 * 1000000LL) /* a connection used this recently is still open */

static const char *TAG = "claude";
static EXT_RAM_BSS_ATTR char s_key[200], s_body[8192], s_answer[12288];
static size_t s_answer_size;
static bool s_overflow;
static claude_answer_cb_t s_on_answer;
static SemaphoreHandle_t s_work, s_lock; /* the lock guards s_body and s_id */
static uint32_t s_id;                    /* question waiting in s_body, 0 for none */
static volatile bool s_wake, s_refused;
static int64_t s_used;                   /* when the connection was last used */

static esp_err_t on_http(esp_http_client_event_t *e)
{
    if (e->event_id == HTTP_EVENT_ON_DATA) {
        if (e->data_len < sizeof(s_answer) - s_answer_size) {
            memcpy(s_answer + s_answer_size, e->data, e->data_len);
            s_answer_size += e->data_len;
        } else {
            s_overflow = true;
        }
    }
    return ESP_OK;
}

/* Returns the HTTP status, 0 without an answer. The answer is in s_answer. */
static int request(esp_http_client_handle_t http, const char *body)
{
    for (int i = 0; i < 2; i++) {
        bool reused = s_used != 0;
        memset(s_answer, 0, s_answer_size);
        s_answer_size = 0;
        s_overflow = false;
        esp_http_client_set_url(http, body ? HOST "/v1/messages" : HOST "/v1/models?limit=1");
        esp_http_client_set_method(http, body ? HTTP_METHOD_POST : HTTP_METHOD_GET);
        esp_http_client_set_post_field(http, body, body ? strlen(body) : 0);
        esp_err_t err = esp_http_client_perform(http);
        esp_http_client_set_post_field(http, NULL, 0);
        if (err == ESP_OK) {
            s_used = esp_timer_get_time();
            return s_overflow ? 0 : esp_http_client_get_status_code(http);
        }
        int status = esp_http_client_get_status_code(http);
        esp_http_client_close(http);
        s_used = 0;
        if (err == ESP_ERR_NOT_SUPPORTED && status == 401) {
            return status; /* the client wanted another way to log in */
        }
        ESP_LOGW(TAG, "no answer: %s", esp_err_to_name(err));
        /* Once more if nothing was sent, or the old connection was closed at the other end. */
        if (s_answer_size || !(reused || err == ESP_ERR_HTTP_CONNECT)) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(reused ? 0 : 500)); /* just after joining, the router may refuse */
    }
    return 0;
}

/* Find Pip's words in the answer and pass them on. */
static void pass_on(uint32_t id)
{
    cJSON *all = cJSON_ParseWithLength(s_answer, s_answer_size), *part, *reply = NULL;
    const char *why = cJSON_GetStringValue(cJSON_GetObjectItem(all, "stop_reason"));
    if (why && !strcmp(why, "end_turn")) {
        const char *text = NULL;
        cJSON_ArrayForEach(part, cJSON_GetObjectItem(all, "content")) {
            const char *type = cJSON_GetStringValue(cJSON_GetObjectItem(part, "type"));
            if (type && !strcmp(type, "text")) {
                text = cJSON_GetStringValue(cJSON_GetObjectItem(part, "text"));
            }
        }
        reply = text ? cJSON_Parse(text) : NULL;
    } else {
        ESP_LOGW(TAG, "no usable answer (%s)", why ? why : "unreadable");
    }
    s_on_answer(id, cJSON_GetStringValue(cJSON_GetObjectItem(reply, "text")),
                cJSON_GetStringValue(cJSON_GetObjectItem(reply, "mood")));
    cJSON_Delete(reply);
    cJSON_Delete(all);
}

static void check_key(int status)
{
    bool refused = status == 401 || status == 403;
    if (refused && !s_refused) {
        ESP_LOGE(TAG, "the key was refused");
    } else if (status == 200 && s_refused) {
        ESP_LOGI(TAG, "the key works again");
    }
    if (status) {
        s_refused = refused;
    }
}

static void claude_task(void *arg)
{
    static EXT_RAM_BSS_ATTR char body[sizeof(s_body)];
    const esp_http_client_config_t config = {
        .url = HOST,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = TIMEOUT_MS,
        .event_handler = on_http,
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
        .keep_alive_enable = true,
        .disable_auto_redirect = true, /* the key goes nowhere else */
    };
    esp_http_client_handle_t http = esp_http_client_init(&config);
    if (!http) {
        ESP_LOGE(TAG, "no memory");
        vTaskDelete(NULL);
    }
    esp_http_client_set_header(http, "x-api-key", s_key);
    esp_http_client_set_header(http, "anthropic-version", "2023-06-01");
    esp_http_client_set_header(http, "anthropic-beta", "server-side-fallback-2026-07-01");
    esp_http_client_set_header(http, "content-type", "application/json");
    s_wake = true;
    while (true) {
        net_wait();
        xSemaphoreTake(s_lock, portMAX_DELAY);
        uint32_t id = s_id;
        s_id = 0;
        if (id) {
            strcpy(body, s_body);
            memset(s_body, 0, sizeof(s_body));
        }
        xSemaphoreGive(s_lock);
        if (id) {
            int status = request(http, body);
            memset(body, 0, sizeof(body));
            check_key(status);
            if (status == 200) {
                pass_on(id);
            } else {
                ESP_LOGW(TAG, "Claude said %d", status); /* 400 also without credit, 429 too many */
                s_on_answer(id, NULL, NULL);
            }
        } else if (s_wake) {
            s_wake = false;
            if (!s_used || s_refused || esp_timer_get_time() - s_used > FRESH_US) {
                int64_t start = esp_timer_get_time();
                int status = request(http, NULL);
                check_key(status);
                ESP_LOGI(TAG, "connected: %d after %lld ms", status, (esp_timer_get_time() - start) / 1000);
            }
        } else {
            xSemaphoreTake(s_work, portMAX_DELAY);
        }
        memset(s_answer, 0, s_answer_size);
        s_answer_size = 0;
    }
}

bool claude_start(claude_answer_cb_t on_answer)
{
    if (!net_get("key", s_key, sizeof(s_key))) {
        return false;
    }
    s_on_answer = on_answer;
    s_work = xSemaphoreCreateBinary();
    s_lock = xSemaphoreCreateMutex();
    if (!s_work || !s_lock ||
        xTaskCreatePinnedToCoreWithCaps(claude_task, "claude", 10240, NULL, 3, NULL, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
        ESP_LOGE(TAG, "no memory");
        s_refused = true;
    }
    return true;
}

bool claude_ready(void)
{
    return net_up() && !s_refused;
}

void claude_wake(void)
{
    s_wake = true;
    xSemaphoreGive(s_work);
}

bool claude_ask(uint32_t id, const char *body)
{
    if (!claude_ready() || strlen(body) >= sizeof(s_body)) {
        return false;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strcpy(s_body, body);
    s_id = id;
    xSemaphoreGive(s_lock);
    xSemaphoreGive(s_work);
    return true;
}
