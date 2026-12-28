#include "deep_sleep.h"

#include "bsp/esp-bsp.h"
#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_sleep.h"
#include "sdkconfig.h"

/* These would drift while the chip sleeps: the touch chip must not be reset, the amplifier
 * must stay off. */
static const struct {
    gpio_num_t pin;
    int level;
} s_held[] = {{BSP_LCD_TOUCH_RST, 1}, {BSP_LCD_RST, 1}, {BSP_POWER_AMP_IO, 0}};
#define HELD (sizeof(s_held) / sizeof(s_held[0]))

bool deep_sleep_woken(void)
{
    gpio_deep_sleep_hold_dis();
    for (int i = 0; i < HELD; i++) {
        gpio_hold_dis(s_held[i].pin);
    }
    rtc_gpio_deinit(BSP_LCD_TOUCH_INT);
    return esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_UNDEFINED;
}

void deep_sleep(void)
{
    for (int i = 0; i < HELD; i++) {
        gpio_set_direction(s_held[i].pin, GPIO_MODE_OUTPUT);
        gpio_set_level(s_held[i].pin, s_held[i].level);
        gpio_hold_en(s_held[i].pin);
    }
    gpio_deep_sleep_hold_en();
    /* The touch chip pulls its line down. */
    rtc_gpio_pullup_en(BSP_LCD_TOUCH_INT);
    rtc_gpio_pulldown_dis(BSP_LCD_TOUCH_INT);
    esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON); /* for the pull-up */
    esp_sleep_enable_ext1_wakeup_io(BIT64(BSP_LCD_TOUCH_INT), ESP_EXT1_WAKEUP_ANY_LOW);
#if CONFIG_LUMIOS_NAP_TEST
    esp_sleep_enable_timer_wakeup(8 * 1000000);
#endif
    esp_deep_sleep_start();
}
