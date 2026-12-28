#include "net.h"

#include <string.h>

#include "cJSON.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "nvs_flash.h"

#define SPACE       "link" /* in the settings storage */
#define RETRY_MAX_S 60
#define HAS_ADDRESS BIT0

static const char *TAG = "net";
static EventGroupHandle_t s_events;
static esp_timer_handle_t s_retry;

/* ---- Settings ---- */

bool net_get(const char *name, char *out, size_t size)
{
    nvs_handle_t h;
    out[0] = '\0';
    if (nvs_open(SPACE, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    bool found = nvs_get_str(h, name, out, &size) == ESP_OK && out[0];
    nvs_close(h);
    return found;
}

void net_set_up(char *json)
{
    static const char *const names[] = {"name", "password", "token", "cert", "key"};
    cJSON *all = cJSON_Parse(json);
    memset(json, 0, strlen(json));
    nvs_handle_t h;
    bool ok = all && nvs_open(SPACE, NVS_READWRITE, &h) == ESP_OK;
    if (ok) {
        ok = nvs_erase_all(h) == ESP_OK;
        for (int i = 0; ok && i < sizeof(names) / sizeof(names[0]); i++) {
            char *value = cJSON_GetStringValue(cJSON_GetObjectItem(all, names[i]));
            if (value) {
                ok = nvs_set_str(h, names[i], value) == ESP_OK;
                memset(value, 0, strlen(value));
            }
        }
        ok = ok && nvs_commit(h) == ESP_OK;
        nvs_close(h);
    }
    cJSON_Delete(all);
    ESP_LOGI(TAG, "%s", ok ? "settings stored, restarting" : "settings were not stored");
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

bool net_start(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        err = nvs_flash_init();
    }
    wifi_config_t config = {.sta = {.pmf_cfg.capable = true, .sae_pwe_h2e = WPA3_SAE_PWE_BOTH,
                                     /* the strongest of several transmitters */
                                     .scan_method = WIFI_ALL_CHANNEL_SCAN}};
    char name[33], password[65];
    bool set = err == ESP_OK && net_get("name", name, sizeof(name)) && net_get("password", password, sizeof(password));
    if (!set) {
        ESP_LOGI(TAG, "Wi-Fi is not set up");
        return false;
    }
    memcpy(config.sta.ssid, name, strnlen(name, sizeof(config.sta.ssid)));
    memcpy(config.sta.password, password, strnlen(password, sizeof(config.sta.password)));
    memset(password, 0, sizeof(password));
    s_events = xEventGroupCreate();
    bool ok = s_events && wifi_start(&config) == ESP_OK;
    memset(&config, 0, sizeof(config));
    if (!ok) {
        ESP_LOGW(TAG, "Wi-Fi could not start");
    }
    return ok;
}

void net_stop(void)
{
    if (s_retry) {
        esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event); /* it would connect again */
        esp_timer_stop(s_retry);
        esp_wifi_stop();
    }
}

bool net_up(void)
{
    return s_events && (xEventGroupGetBits(s_events) & HAS_ADDRESS);
}

void net_wait(void)
{
    xEventGroupWaitBits(s_events, HAS_ADDRESS, pdFALSE, pdTRUE, portMAX_DELAY);
}
