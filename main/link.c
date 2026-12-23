#include "link.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "lwip/sockets.h"
#include "nvs_flash.h"

#define SPACE       "link"        /* in the settings storage */
#define CALL        "LUMI1 "      /* the relay's call, then its port */
#define CALL_PORT   4750
#define LINE_MAX_   8192          /* longest line either way */
#define SILENCE_US  (7 * 1000000LL) /* the relay says hello every 2 s */
#define RETRY_MAX_S 60

static const char *TAG = "link";

static EXT_RAM_BSS_ATTR char s_token[80], s_cert[1600], s_in[LINE_MAX_], s_out[LINE_MAX_];
static size_t s_out_size;        /* waiting to be sent; guarded by s_lock */
static SemaphoreHandle_t s_lock;
static EventGroupHandle_t s_events;
static esp_timer_handle_t s_retry;
static volatile bool s_up;
static void (*s_on_line)(char *);

#define HAS_ADDRESS BIT0

/* ---- Settings ---- */

static bool get(nvs_handle_t h, const char *name, char *out, size_t size)
{
    return nvs_get_str(h, name, out, &size) == ESP_OK && out[0];
}

void link_set_up(char *json)
{
    static const char *const names[] = {"name", "password", "token", "cert"};
    cJSON *all = cJSON_Parse(json);
    memset(json, 0, strlen(json));
    nvs_handle_t h;
    bool ok = all && nvs_open(SPACE, NVS_READWRITE, &h) == ESP_OK;
    if (ok) {
        ok = nvs_erase_all(h) == ESP_OK;
        for (int i = 0; ok && cJSON_GetArraySize(all) && i < 4; i++) {
            char *value = cJSON_GetStringValue(cJSON_GetObjectItem(all, names[i]));
            ok = value && nvs_set_str(h, names[i], value) == ESP_OK;
            if (value) {
                memset(value, 0, strlen(value));
            }
        }
        ok = ok && nvs_commit(h) == ESP_OK;
        nvs_close(h);
    }
    cJSON_Delete(all);
    ESP_LOGI(TAG, "%s", ok ? "Wi-Fi settings stored, restarting" : "Wi-Fi settings were not stored");
    if (ok) {
        vTaskDelay(pdMS_TO_TICKS(300));
        esp_restart();
    }
}

/* ---- Wi-Fi ---- */

static void retry(void *arg)
{
    esp_wifi_connect();
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    static int failures;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *why = data;
        xEventGroupClearBits(s_events, HAS_ADDRESS);
        int wait = failures < 6 ? 1 << failures : RETRY_MAX_S;
        failures++;
        ESP_LOGW(TAG, "no Wi-Fi (reason %d), next try in %d s", why->reason, wait);
        esp_timer_stop(s_retry);
        esp_timer_start_once(s_retry, wait * 1000000LL);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        failures = 0;
        ESP_LOGI(TAG, "on the home network");
        xEventGroupSetBits(s_events, HAS_ADDRESS);
    }
}

static esp_err_t wifi_start(wifi_config_t *config)
{
    esp_log_level_set("wifi", ESP_LOG_WARN); /* it would log the network's name */
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "network");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "events");
    esp_netif_create_default_wifi_sta();
    const esp_timer_create_args_t timer = {.callback = retry, .name = "wifi"};
    ESP_RETURN_ON_ERROR(esp_timer_create(&timer, &s_retry), TAG, "timer");
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init), TAG, "Wi-Fi");
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "storage");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL), TAG, "events");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL), TAG, "events");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "mode");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, config), TAG, "settings");
    return esp_wifi_start();
}

/* ---- The relay ---- */

/* Wait up to a second for the relay's call. */
static bool hear_call(int sock, char *address, size_t size, int *port)
{
    char text[32];
    struct sockaddr_in from;
    socklen_t length = sizeof(from);
    int n = recvfrom(sock, text, sizeof(text) - 1, 0, (struct sockaddr *)&from, &length);
    if (n <= 0) {
        return false;
    }
    text[n] = '\0';
    if (strncmp(text, CALL, strlen(CALL))) {
        return false;
    }
    *port = atoi(text + strlen(CALL));
    inet_ntoa_r(from.sin_addr, address, size);
    return *port > 0 && *port < 65536;
}

static bool write_all(esp_tls_t *tls, const char *data, size_t size)
{
    while (size) {
        ssize_t n = esp_tls_conn_write(tls, data, size);
        if (n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        data += n;
        size -= n;
    }
    return true;
}

static bool send_waiting(esp_tls_t *tls)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool ok = !s_out_size || write_all(tls, s_out, s_out_size);
    memset(s_out, 0, s_out_size);
    s_out_size = 0;
    xSemaphoreGive(s_lock);
    return ok;
}

/* Pass lines on until the connection ends. */
static void talk(esp_tls_t *tls)
{
    int sock;
    if (esp_tls_get_conn_sockfd(tls, &sock) != ESP_OK) {
        return;
    }
    size_t n = 0;
    int64_t heard = esp_timer_get_time();
    while (esp_timer_get_time() - heard < SILENCE_US && send_waiting(tls)) {
        if (esp_tls_get_bytes_avail(tls) <= 0) {
            fd_set ready;
            FD_ZERO(&ready);
            FD_SET(sock, &ready);
            struct timeval wait = {.tv_usec = 20000};
            if (select(sock + 1, &ready, NULL, NULL, &wait) == 0) {
                continue;
            }
        }
        ssize_t got = esp_tls_conn_read(tls, s_in + n, sizeof(s_in) - 1 - n);
        if (got == ESP_TLS_ERR_SSL_WANT_READ || got == ESP_TLS_ERR_SSL_WANT_WRITE) {
            continue;
        }
        if (got <= 0) {
            break;
        }
        n += got;
        s_in[n] = '\0';
        char *line = s_in, *end;
        while ((end = strchr(line, '\n'))) {
            *end = '\0';
            heard = esp_timer_get_time();
            if (!s_up) {
                s_up = true; /* it speaks only after it checked the token */
                ESP_LOGI(TAG, "relay connected");
            }
            s_on_line(line);
            line = end + 1;
        }
        size_t rest = s_in + n - line;
        memmove(s_in, line, rest);
        memset(s_in + rest, 0, n - rest);
        n = rest;
        if (n == sizeof(s_in) - 1) {
            break; /* too long to be ours */
        }
    }
    memset(s_in, 0, sizeof(s_in));
}

static void link_task(void *arg)
{
    while (true) {
        xEventGroupWaitBits(s_events, HAS_ADDRESS, pdFALSE, pdTRUE, portMAX_DELAY);
        int sock = socket(AF_INET, SOCK_DGRAM, 0);
        struct sockaddr_in any = {.sin_family = AF_INET, .sin_port = htons(CALL_PORT), .sin_addr.s_addr = INADDR_ANY};
        struct timeval second = {.tv_sec = 1};
        char address[16];
        int port = 0;
        bool called = false;
        if (sock >= 0 && bind(sock, (struct sockaddr *)&any, sizeof(any)) == 0 &&
            setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &second, sizeof(second)) == 0) {
            while (!called && (xEventGroupGetBits(s_events) & HAS_ADDRESS)) {
                called = hear_call(sock, address, sizeof(address), &port);
            }
        }
        if (sock >= 0) {
            close(sock);
        }
        esp_tls_t *tls = called ? esp_tls_init() : NULL;
        if (tls) {
            /* The certificate is the relay's own, so its name says nothing more. */
            const esp_tls_cfg_t config = {
                .cacert_buf = (const unsigned char *)s_cert,
                .cacert_bytes = strlen(s_cert) + 1,
                .skip_common_name = true,
                .timeout_ms = 8000,
            };
            if (esp_tls_conn_new_sync(address, strlen(address), port, &config, tls) == 1) {
                if (write_all(tls, s_token, strlen(s_token)) && write_all(tls, "\n", 1)) {
                    talk(tls);
                }
            } else {
                ESP_LOGW(TAG, "the relay called, but no secure connection was possible");
            }
            if (s_up) {
                ESP_LOGI(TAG, "relay gone");
            }
            s_up = false;
            esp_tls_conn_destroy(tls);
        }
        xSemaphoreTake(s_lock, portMAX_DELAY);
        memset(s_out, 0, s_out_size); /* never send old words later */
        s_out_size = 0;
        xSemaphoreGive(s_lock);
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

bool link_up(void)
{
    return s_up;
}

bool link_send(const char *line)
{
    size_t size = strlen(line);
    if (!s_up || size + 1 > sizeof(s_out)) {
        return false;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    memcpy(s_out, line, size);
    s_out[size] = '\n';
    s_out_size = size + 1;
    xSemaphoreGive(s_lock);
    return true;
}

void link_start(void (*on_line)(char *line))
{
    s_on_line = on_line;
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        err = nvs_flash_init();
    }
    nvs_handle_t h;
    wifi_config_t config = {.sta = {.pmf_cfg.capable = true, .sae_pwe_h2e = WPA3_SAE_PWE_BOTH,
                                     /* the strongest of several transmitters */
                                     .scan_method = WIFI_ALL_CHANNEL_SCAN}};
    char name[33] = "", password[65] = "";
    if (err != ESP_OK || nvs_open(SPACE, NVS_READONLY, &h) != ESP_OK) {
        ESP_LOGI(TAG, "Wi-Fi is not set up");
        return;
    }
    bool set = get(h, "name", name, sizeof(name)) && get(h, "password", password, sizeof(password)) &&
               get(h, "token", s_token, sizeof(s_token)) && get(h, "cert", s_cert, sizeof(s_cert));
    nvs_close(h);
    memcpy(config.sta.ssid, name, strnlen(name, sizeof(config.sta.ssid)));
    memcpy(config.sta.password, password, strnlen(password, sizeof(config.sta.password)));
    memset(password, 0, sizeof(password));
    s_lock = xSemaphoreCreateMutex();
    s_events = xEventGroupCreate();
    if (!set || !s_lock || !s_events || wifi_start(&config) != ESP_OK) {
        ESP_LOGW(TAG, "%s", set ? "Wi-Fi could not start" : "Wi-Fi is not set up");
    } else if (xTaskCreatePinnedToCoreWithCaps(link_task, "link", 8192, NULL, 3, NULL, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
        ESP_LOGE(TAG, "no memory for the connection");
    }
    memset(&config, 0, sizeof(config));
}
