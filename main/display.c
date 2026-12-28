#include "display.h"

#include "bsp/esp-bsp.h"
#include "bsp/touch.h"
#include "esp_check.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lv_adapter.h"

/* The driver copies the picture from PSRAM to internal RAM piece by piece. Small pieces, of
 * which CONFIG_BSP_LCD_TRANS_QUEUE_DEPTH are under way at once, keep that copy small. */
#define PIECE_BYTES (8 * 1024)

static const char *TAG = "display";
static esp_lcd_panel_handle_t s_panel;
static lv_display_t *s_display;

/* The panel only accepts areas that start on even and end on odd coordinates. */
static void round_area(lv_event_t *e)
{
    lv_area_t *area = lv_event_get_param(e);
    area->x1 &= ~1;
    area->y1 &= ~1;
    area->x2 |= 1;
    area->y2 |= 1;
}

/* The same steps as bsp_display_start(), apart from the size of a piece. */
lv_display_t *display_start(void)
{
    bsp_display_cfg_t cfg = {
        .lv_adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG(),
        .rotation = ESP_LV_ADAPTER_ROTATE_0,
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
        .touch_flags = {.mirror_x = 1, .mirror_y = 1},
    };
    ESP_RETURN_ON_FALSE(esp_lv_adapter_init(&cfg.lv_adapter_cfg) == ESP_OK, NULL, TAG, "LVGL failed");

    const bsp_display_config_t bus = {.max_transfer_sz = PIECE_BYTES};
    esp_lcd_panel_handle_t panel;
    esp_lcd_panel_io_handle_t io;
    ESP_RETURN_ON_FALSE(bsp_display_new(&bus, &panel, &io) == ESP_OK, NULL, TAG, "panel failed");

    esp_lv_adapter_display_config_t config = {
        .panel = panel,
        .panel_io = io,
        .profile = {
            .interface = ESP_LV_ADAPTER_PANEL_IF_OTHER,
            .rotation = cfg.rotation,
            .hor_res = BSP_LCD_H_RES,
            .ver_res = BSP_LCD_V_RES,
            .buffer_height = 50,
            .use_psram = true,
            .require_double_buffer = true,
        },
        .tear_avoid_mode = cfg.tear_avoid_mode,
    };
    lv_display_t *display = esp_lv_adapter_register_display(&config);
    ESP_RETURN_ON_FALSE(display, NULL, TAG, "display failed");
    lv_display_add_event_cb(display, round_area, LV_EVENT_INVALIDATE_AREA, NULL);

    esp_lcd_touch_handle_t touch;
    ESP_RETURN_ON_FALSE(bsp_touch_new(&cfg, &touch) == ESP_OK, NULL, TAG, "touch failed");
    const esp_lv_adapter_touch_config_t touch_config = ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(display, touch);
    ESP_RETURN_ON_FALSE(esp_lv_adapter_register_touch(&touch_config), NULL, TAG, "touch input failed");
    ESP_RETURN_ON_FALSE(bsp_display_brightness_init() == ESP_OK, NULL, TAG, "brightness failed");
    ESP_RETURN_ON_FALSE(esp_lv_adapter_start() == ESP_OK, NULL, TAG, "LVGL task failed");
    s_panel = panel;
    s_display = display;
    return display;
}

void display_on(bool on)
{
    if (on) {
        lv_display_enable_invalidation(s_display, true);
        lv_obj_invalidate(lv_screen_active());
        lv_refr_now(s_display); /* first, or the old picture would show */
    } else {
        lv_display_enable_invalidation(s_display, false);
    }
    esp_lcd_panel_disp_on_off(s_panel, on);
}

void display_shut_down(void)
{
    esp_lcd_panel_disp_on_off(s_panel, false);
    esp_lcd_panel_disp_sleep(s_panel, true);
}
