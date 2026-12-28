#include "motion.h"

#include "bsp/esp-bsp.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"

#define ADDRESS   0x6B
#define WHO_AM_I  0x00 /* reads 5 */
#define CTRL1     0x02
#define CTRL2     0x03
#define CTRL7     0x08
#define DATA      0x35 /* x, y, z: 2 bytes each, low byte first */
#define PER_G     4096.0f

static const char *TAG = "motion";
static i2c_master_dev_handle_t s_sensor;
static void (*s_on_move)(move_t);

static bool set(uint8_t reg, uint8_t value)
{
    const uint8_t out[] = {reg, value};
    return i2c_master_transmit(s_sensor, out, sizeof(out), 50) == ESP_OK;
}

static bool get(uint8_t reg, uint8_t *in, size_t n)
{
    return i2c_master_transmit_receive(s_sensor, &reg, 1, in, n, 50) == ESP_OK;
}

static void motion_task(void *arg)
{
    static moves_t moves;
    float most = 0;
    int count = 0, failed = 0;
    vTaskDelay(pdMS_TO_TICKS(500)); /* its first values are not real */
    TickType_t next = xTaskGetTickCount();
    while (true) {
        xTaskDelayUntil(&next, pdMS_TO_TICKS(1000 / MOVES_HZ));
        uint8_t raw[6];
        if (!get(DATA, raw, sizeof(raw))) {
            failed++;
            continue;
        }
        float g[3];
        for (int i = 0; i < 3; i++) {
            g[i] = (int16_t)(raw[2 * i] | raw[2 * i + 1] << 8) / PER_G;
        }
        move_t move = moves_push(&moves, g[0], g[1], g[2]);
        most = moves.change > most ? moves.change : most;
        if (move != MOVE_NONE) {
            ESP_LOGI(TAG, "%s", move == MOVE_SHAKEN ? "shaken" : "picked up");
            s_on_move(move);
        }
        if (++count == 30 * MOVES_HZ) {
            ESP_LOGI(TAG, "strongest movement %.2f g, now %.2f %.2f %.2f, %d values missed", most, moves.now[0], moves.now[1], moves.now[2], failed);
            most = 0;
            count = failed = 0;
        }
    }
}

void motion_start(void (*on_move)(move_t move))
{
    const i2c_device_config_t config = {.device_address = ADDRESS, .scl_speed_hz = 400000};
    uint8_t id = 0;
    s_on_move = on_move;
    /* 8 g range, 125 values per second, acceleration only. */
    if (i2c_master_bus_add_device(bsp_i2c_get_handle(), &config, &s_sensor) != ESP_OK || !get(WHO_AM_I, &id, 1) || id != 5 ||
        !set(CTRL1, 0x40) || !set(CTRL2, 0x26) || !set(CTRL7, 0x01)) {
        ESP_LOGW(TAG, "no motion sensor");
    } else if (xTaskCreatePinnedToCoreWithCaps(motion_task, "motion", 4096, NULL, 2, NULL, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
        ESP_LOGE(TAG, "no memory");
    }
}

void motion_shut_down(void)
{
    if (s_sensor) {
        set(CTRL7, 0x00);
        set(CTRL1, 0x41); /* stops its clock too */
    }
}
