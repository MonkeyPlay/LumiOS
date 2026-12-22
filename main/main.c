#include "bsp/esp-bsp.h"
#include "esp_check.h"
#include "esp_log.h"
#include "pet.h"

static const char *TAG = "lumios";

static const pet_t *s_pet = &pet_lumi;

static void screen_clicked(lv_event_t *e)
{
    s_pet->on_tap(lv_event_get_user_data(e));
}

void app_main(void)
{
    if (bsp_display_start() == NULL) {
        ESP_LOGE(TAG, "Display failed to start");
        return;
    }

    /* LVGL is not thread safe: hold the lock for every call outside its callbacks. */
    ESP_ERROR_CHECK(bsp_display_lock(-1));

    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *root = s_pet->create(screen);
    lv_obj_add_event_cb(screen, screen_clicked, LV_EVENT_CLICKED, root);

    bsp_display_unlock();

    ESP_LOGI(TAG, "%s is awake", s_pet->name);
}
