#include "power.h"

#include "battery.h"
#include "bsp/esp-bsp.h"
#include "esp_log.h"

#define ADDRESS  0x34
#define STATUS   0x00 /* bit 5: USB power, bit 3: battery present; next byte, bits 5 and 6: 1 is charging */
#define VOLTAGE  0x34 /* millivolts: 5 high bits, then 8 low bits */
#define PERCENT  0xA4

static const char *TAG = "power";
static i2c_master_dev_handle_t s_chip;
static battery_t s_battery;

static bool get(uint8_t reg, uint8_t *in, size_t n)
{
    return i2c_master_transmit_receive(s_chip, &reg, 1, in, n, 50) == ESP_OK;
}

void power_start(void)
{
    const i2c_device_config_t config = {.device_address = ADDRESS, .scl_speed_hz = 400000};
    if (i2c_master_bus_add_device(bsp_i2c_get_handle(), &config, &s_chip) != ESP_OK) {
        s_chip = NULL;
        ESP_LOGW(TAG, "no power chip");
        return;
    }
    power_low(); /* for the log; a warning now would come before anyone is there */
    s_battery = (battery_t){0};
}

bool power_read(power_t *p)
{
    uint8_t status[2], volts[2], percent;
    if (!s_chip || !get(STATUS, status, 2) || !get(VOLTAGE, volts, 2) || !get(PERCENT, &percent, 1)) {
        return false;
    }
    p->usb = status[0] >> 5 & 1;
    p->battery = status[0] >> 3 & 1;
    p->charging = p->battery && (status[1] >> 5 & 3) == 1;
    p->percent = percent > 100 ? 100 : percent;
    p->millivolts = (volts[0] & 0x1F) << 8 | volts[1];
    return true;
}

bool power_low(void)
{
    power_t p;
    if (!power_read(&p) || !p.battery) {
        return false;
    }
    ESP_LOGI(TAG, "battery %d%%, %d mV, %s", p.percent, p.millivolts, p.charging ? "charging" : p.usb ? "plugged in" : "in use");
    return battery_warn(&s_battery, p.usb, p.percent, p.millivolts);
}
