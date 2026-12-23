/* Pip, a sleepy cinnamon capybara. The whole round screen is the face.
 * The muzzle stays put; only eyes, cheeks and mouth move, so little is redrawn. */
#include "pet.h"

#define FUR        0xB8703F
#define MUZZLE     0xD9A273
#define DARK       0x2B1810
#define CHEEK      0xE58A73
#define MIC_RING   0xFF4D4D

#define EYE_W      64
#define EYE_OPEN   76
#define EYE_SHUT   8
#define MOUTH_SHUT 6
#define MOUTH_OPEN 52

static lv_obj_t *s_eye[2], *s_glint[2], *s_cheek[2], *s_mouth, *s_ring;
static pet_state_t s_state;

static lv_obj_t *add_shape(lv_obj_t *parent, int w, int h, uint32_t color, int x, int y)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_radius(obj, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_align(obj, LV_ALIGN_CENTER, x, y);
    /* Let touches fall through to the screen. */
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return obj;
}

static void set_height(void *obj, int32_t h) { lv_obj_set_height(obj, h); }
static void set_drop(void *obj, int32_t y) { lv_obj_set_style_translate_y(obj, y, 0); }
static void set_glance(void *obj, int32_t x) { lv_obj_set_style_translate_x(obj, x, 0); }

static void move_eye(int i, int height)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_eye[i]);
    lv_anim_set_exec_cb(&a, set_height);
    lv_anim_set_values(&a, lv_obj_get_style_height(s_eye[i], 0), height);
    lv_anim_set_duration(&a, 120);
    lv_anim_start(&a); /* replaces any running eye animation */
}

static void blink(lv_timer_t *t)
{
    lv_timer_set_period(t, lv_rand(2200, 6000));
    if (s_state != PET_LISTENING && s_state != PET_SPEAKING) {
        return;
    }
    for (int i = 0; i < 2; i++) {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, s_eye[i]);
        lv_anim_set_exec_cb(&a, set_height);
        lv_anim_set_values(&a, EYE_OPEN, EYE_SHUT);
        lv_anim_set_duration(&a, 80);
        lv_anim_set_reverse_duration(&a, 110);
        lv_anim_start(&a);
    }
}

static void glance(bool on)
{
    for (int i = 0; i < 2; i++) {
        lv_anim_delete(s_glint[i], set_glance);
        set_glance(s_glint[i], 0);
        if (on) {
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, s_glint[i]);
            lv_anim_set_exec_cb(&a, set_glance);
            lv_anim_set_values(&a, -12, 12);
            lv_anim_set_duration(&a, 700);
            lv_anim_set_reverse_duration(&a, 700);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
            lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
            lv_anim_start(&a);
        }
    }
}

static void pip_set_mouth(int percent)
{
    percent = LV_CLAMP(0, percent, 100);
    set_height(s_mouth, MOUTH_SHUT + (MOUTH_OPEN - MOUTH_SHUT) * percent / 100);
}

static void pip_set_state(pet_state_t state)
{
    s_state = state;
    move_eye(0, state == PET_ASLEEP ? EYE_SHUT : EYE_OPEN);
    move_eye(1, state == PET_ASLEEP || state == PET_PEEKING ? EYE_SHUT : EYE_OPEN);
    lv_obj_set_flag(s_ring, LV_OBJ_FLAG_HIDDEN, state != PET_LISTENING);
    glance(state == PET_THINKING);
    pip_set_mouth(0);
}

static void pip_create(lv_obj_t *parent)
{
    lv_obj_set_style_bg_color(parent, lv_color_hex(FUR), 0);

    for (int i = 0; i < 2; i++) {
        int side = i == 0 ? -1 : 1;
        s_eye[i] = add_shape(parent, EYE_W, EYE_SHUT, DARK, side * 100, -62);
        s_glint[i] = add_shape(s_eye[i], 18, 18, 0xFFFFFF, 6, -16);
        s_cheek[i] = add_shape(parent, 62, 36, CHEEK, side * 160, 26);

        /* Slow breathing. */
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, s_cheek[i]);
        lv_anim_set_exec_cb(&a, set_drop);
        lv_anim_set_values(&a, -5, 5);
        lv_anim_set_duration(&a, 2100);
        lv_anim_set_reverse_duration(&a, 2100);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_start(&a);
    }

    lv_obj_t *muzzle = add_shape(parent, 210, 180, MUZZLE, 0, 84);
    add_shape(muzzle, 92, 48, DARK, 0, -44);
    s_mouth = add_shape(muzzle, 60, MOUTH_SHUT, DARK, 0, 34);

    s_ring = add_shape(parent, 462, 462, FUR, 0, 0);
    lv_obj_set_style_bg_opa(s_ring, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(s_ring, lv_color_hex(MIC_RING), 0);
    lv_obj_set_style_border_width(s_ring, 12, 0);

    lv_timer_create(blink, 3000, NULL);
    pip_set_state(PET_ASLEEP);
}

const pet_t pet_pip = {
    .name = "Pip",
    .create = pip_create,
    .set_state = pip_set_state,
    .set_mouth = pip_set_mouth,
};
