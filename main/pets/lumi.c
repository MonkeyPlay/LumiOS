/* Lumi: a round blob that bobs and blinks, and hops and blushes when tapped. */
#include "pet.h"

#define EYE_W      34
#define EYE_H      48
#define EYE_SHUT_H 4
#define BOB_PX     10
#define HOP_PX     70

static lv_obj_t *s_cheeks[2];

static lv_obj_t *add_shape(lv_obj_t *parent, int w, int h, uint32_t color, int x, int y)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_radius(obj, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_align(obj, LV_ALIGN_CENTER, x, y);
    /* Let taps fall through to the screen. */
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return obj;
}

static void set_y(void *obj, int32_t y)
{
    lv_obj_set_y(obj, y);
}

static void set_height(void *obj, int32_t h)
{
    lv_obj_set_height(obj, h);
}

/* Hops use translate_y so they add to the bob, which uses y. */
static void set_hop(void *obj, int32_t y)
{
    lv_obj_set_style_translate_y(obj, y, 0);
}

static void set_blush(bool on)
{
    for (int i = 0; i < 2; i++) {
        lv_obj_set_flag(s_cheeks[i], LV_OBJ_FLAG_HIDDEN, !on);
    }
}

static void hop_done(lv_anim_t *a)
{
    set_blush(false);
}

static void start_bob(lv_obj_t *body)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, body);
    lv_anim_set_exec_cb(&a, set_y);
    lv_anim_set_values(&a, -BOB_PX, BOB_PX);
    lv_anim_set_duration(&a, 1400);
    lv_anim_set_reverse_duration(&a, 1400);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}

static void start_blink(lv_obj_t *eye)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, eye);
    lv_anim_set_exec_cb(&a, set_height);
    lv_anim_set_values(&a, EYE_H, EYE_SHUT_H);
    lv_anim_set_duration(&a, 90);
    lv_anim_set_reverse_duration(&a, 120);
    lv_anim_set_delay(&a, 2000);
    lv_anim_set_repeat_delay(&a, 3200);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}

static lv_obj_t *lumi_create(lv_obj_t *parent)
{
    lv_obj_t *body = add_shape(parent, 260, 240, 0x7FE3C4, 0, 0);

    for (int i = 0; i < 2; i++) {
        int side = i == 0 ? -1 : 1;
        lv_obj_t *eye = add_shape(body, EYE_W, EYE_H, 0x14302A, side * 48, -22);
        start_blink(eye);
        s_cheeks[i] = add_shape(body, 36, 20, 0xFF8FA3, side * 82, 24);
    }
    set_blush(false);

    /* Smile: the lower part of a ring. */
    lv_obj_t *smile = lv_arc_create(body);
    lv_obj_remove_style_all(smile);
    lv_obj_set_size(smile, 56, 56);
    lv_obj_align(smile, LV_ALIGN_CENTER, 0, 14);
    lv_arc_set_bg_angles(smile, 30, 150);
    lv_obj_set_style_arc_width(smile, 7, LV_PART_MAIN);
    lv_obj_set_style_arc_color(smile, lv_color_hex(0x14302A), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(smile, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(smile, true, LV_PART_MAIN);
    lv_obj_remove_flag(smile, LV_OBJ_FLAG_CLICKABLE);

    start_bob(body);
    return body;
}

static void lumi_on_tap(lv_obj_t *body)
{
    /* Ignore taps mid-hop so the pet never snaps back to the ground. */
    if (lv_anim_get(body, set_hop) != NULL) {
        return;
    }
    set_blush(true);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, body);
    lv_anim_set_exec_cb(&a, set_hop);
    lv_anim_set_values(&a, 0, -HOP_PX);
    lv_anim_set_duration(&a, 220);
    lv_anim_set_reverse_duration(&a, 260);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_repeat_count(&a, 2);
    lv_anim_set_completed_cb(&a, hop_done);
    lv_anim_start(&a);
}

const pet_t pet_lumi = {
    .name = "Lumi",
    .create = lumi_create,
    .on_tap = lumi_on_tap,
};
