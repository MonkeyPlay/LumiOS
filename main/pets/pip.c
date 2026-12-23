/* Pip, a sleepy capybara. The whole round screen is the face.
 *
 * The face is drawn from shapes measured on the 1254 x 1254 reference pictures, so all
 * "art" coordinates below are pixels in those pictures. Each moving part is painted once
 * into a small transparent image at start-up. The muzzle stays put; only eyes, brows,
 * cheeks and mouth move, so little is redrawn. */
#include "pet.h"

#include <math.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define IMAGE_ALLOC(n) heap_caps_malloc(n, MALLOC_CAP_SPIRAM)
#else
#define IMAGE_ALLOC(n) lv_malloc(n) /* preview on a computer */
#endif

#define FUR        0xF4A45E
#define MUZZLE     0xCC835A
#define DARK       0x5C2E17
#define CHEEK      0xFEA486
#define BLUSH      0xED795C
#define TUFT       0xD56A2A
#define CREAM      0xFDEBD3
#define SAND       0xF0BC80
#define AMBER      0xC36502
#define TONGUE     0xF98B74
#define MIC_RING   0xFF3030

#define ART        1254
#define SCREEN     466
#define PX(art)    ((art) * (float)SCREEN / ART)
#define MIRROR(x)  (1251 - (x)) /* the pictures are symmetrical about x = 625.5 */

#define EYE_W      74
#define EYE_OPEN   78
#define EYE_SHUT   14 /* at this height the closed lid takes over */

#define MOUTHS     5  /* 0 is closed */
#define MOUTH_TOP  792
#define MOUTH_REST 3  /* the happy open mouth of the awake picture */

typedef struct {
    float x, y;
} pt_t;

static lv_obj_t *s_eye[2], *s_lid[2], *s_brow[2], *s_mouth, *s_ring;
static lv_image_dsc_t *s_mouths[MOUTHS];
static int s_mouth_now;
static pet_state_t s_state;

/* ---- Painting ---- */

typedef struct {
    lv_image_dsc_t dsc; /* first, so a layer is also its image */
    uint8_t *data;
    float x, y; /* top left corner in art coordinates */
} layer_t;

static layer_t *new_layer(float x0, float y0, float x1, float y1)
{
    layer_t *l = lv_malloc_zeroed(sizeof(*l));
    LV_ASSERT_MALLOC(l);
    int w = (int)ceilf(PX(x1 - x0)), h = (int)ceilf(PX(y1 - y0));
    size_t size = (size_t)w * h * 4;
    l->data = IMAGE_ALLOC(size);
    LV_ASSERT_MALLOC(l->data);
    memset(l->data, 0, size);
    l->x = x0;
    l->y = y0;
    l->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    l->dsc.header.cf = LV_COLOR_FORMAT_ARGB8888;
    l->dsc.header.w = w;
    l->dsc.header.h = h;
    l->dsc.header.stride = w * 4;
    l->dsc.data_size = size;
    l->dsc.data = l->data;
    return l;
}

/* The art position of a pixel's centre. */
static pt_t art_at(const layer_t *l, int px, int py)
{
    return (pt_t){l->x + (px + 0.5f) * ART / SCREEN, l->y + (py + 0.5f) * ART / SCREEN};
}

/* Blend a colour over a pixel. `outside` is the distance to the shape's edge in art units. */
static void blend(layer_t *l, int px, int py, float outside, uint32_t color)
{
    float a = LV_CLAMP(0.0f, 0.5f - PX(outside), 1.0f);
    if (a <= 0) {
        return;
    }
    uint8_t *p = l->data + ((size_t)py * l->dsc.header.w + px) * 4;
    float under = p[3] / 255.0f * (1 - a), total = a + under;
    for (int c = 0; c < 3; c++) {
        float over = (color >> (8 * c)) & 0xFF;
        p[c] = (uint8_t)((over * a + p[c] * under) / total + 0.5f);
    }
    p[3] = (uint8_t)(total * 255 + 0.5f);
}

/* The pixels of a layer that a shape between two art positions can touch. Skipping the rest
 * keeps start-up short. */
static lv_area_t touched(const layer_t *l, float x0, float y0, float x1, float y1)
{
    return (lv_area_t){
        .x1 = LV_MAX(0, (int)floorf(PX(x0 - l->x)) - 2),
        .y1 = LV_MAX(0, (int)floorf(PX(y0 - l->y)) - 2),
        .x2 = LV_MIN((int)l->dsc.header.w - 1, (int)ceilf(PX(x1 - l->x)) + 2),
        .y2 = LV_MIN((int)l->dsc.header.h - 1, (int)ceilf(PX(y1 - l->y)) + 2),
    };
}

/* An ellipse turned by `deg`. The lower half may have its own height, for egg shapes. */
static void paint_egg(layer_t *l, float cx, float cy, float rx, float up, float down, float deg, uint32_t color)
{
    float cs = cosf(deg * 0.0174533f), sn = sinf(deg * 0.0174533f);
    float reach = LV_MAX(rx, LV_MAX(up, down));
    lv_area_t box = touched(l, cx - reach, cy - reach, cx + reach, cy + reach);
    for (int py = box.y1; py <= box.y2; py++) {
        for (int px = box.x1; px <= box.x2; px++) {
            pt_t p = art_at(l, px, py);
            float dx = p.x - cx, dy = p.y - cy;
            float u = dx * cs + dy * sn, v = dy * cs - dx * sn, ry = v < 0 ? up : down;
            float k = sqrtf(u * u / (rx * rx) + v * v / (ry * ry));
            float slope = sqrtf(u * u / (rx * rx * rx * rx) + v * v / (ry * ry * ry * ry));
            blend(l, px, py, slope > 0 ? (k - 1) * k / slope : -rx, color);
        }
    }
}

static void paint_ellipse(layer_t *l, float cx, float cy, float rx, float ry, float deg, uint32_t color)
{
    paint_egg(l, cx, cy, rx, ry, ry, deg, color);
}

/* The circle through three points. Returns false if they are in line. */
static bool circle_through(pt_t a, pt_t m, pt_t b, pt_t *centre, float *radius)
{
    float bx = m.x - a.x, by = m.y - a.y, cx = b.x - a.x, cy = b.y - a.y;
    float d = 2 * (bx * cy - by * cx);
    if (fabsf(d) < 1) {
        return false;
    }
    float b2 = bx * bx + by * by, c2 = cx * cx + cy * cy;
    float ux = (cy * b2 - by * c2) / d, uy = (bx * c2 - cx * b2) / d;
    *centre = (pt_t){a.x + ux, a.y + uy};
    *radius = sqrtf(ux * ux + uy * uy);
    return true;
}

/* A round-ended brush stroke along the arc from a through mid to b, with its own radius at
 * each. */
static void paint_stroke(layer_t *l, pt_t a, pt_t mid, pt_t b, float ra, float rmid, float rb, uint32_t color)
{
    enum { STEPS = 16 };
    float x[STEPS + 1], y[STEPS + 1], r[STEPS + 1], radius, from = 0, sweep = 0;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    pt_t c;
    bool curved = circle_through(a, mid, b, &c, &radius);
    if (curved) {
        /* All strokes here turn less than half a circle to either side of mid. */
        float at_mid = atan2f(mid.y - c.y, mid.x - c.x);
        from = remainderf(atan2f(a.y - c.y, a.x - c.x) - at_mid, 6.2831853f);
        sweep = remainderf(atan2f(b.y - c.y, b.x - c.x) - at_mid, 6.2831853f) - from;
        from += at_mid;
    }
    for (int i = 0; i <= STEPS; i++) {
        float t = (float)i / STEPS;
        float wa = (1 - t) * (1 - 2 * t), wm = 4 * t * (1 - t), wb = t * (2 * t - 1);
        x[i] = curved ? c.x + radius * cosf(from + sweep * t) : a.x + (b.x - a.x) * t;
        y[i] = curved ? c.y + radius * sinf(from + sweep * t) : a.y + (b.y - a.y) * t;
        r[i] = wa * ra + wm * rmid + wb * rb;
        x0 = LV_MIN(x0, x[i] - r[i]), x1 = LV_MAX(x1, x[i] + r[i]);
        y0 = LV_MIN(y0, y[i] - r[i]), y1 = LV_MAX(y1, y[i] + r[i]);
    }
    lv_area_t box = touched(l, x0, y0, x1, y1);
    for (int py = box.y1; py <= box.y2; py++) {
        for (int px = box.x1; px <= box.x2; px++) {
            pt_t p = art_at(l, px, py);
            float best = 1e9f;
            for (int i = 0; i < STEPS; i++) {
                float dx = x[i + 1] - x[i], dy = y[i + 1] - y[i];
                float len2 = dx * dx + dy * dy;
                float t = len2 > 0 ? ((p.x - x[i]) * dx + (p.y - y[i]) * dy) / len2 : 0;
                t = LV_CLAMP(0.0f, t, 1.0f);
                float ex = p.x - x[i] - t * dx, ey = p.y - y[i] - t * dy;
                float d = sqrtf(ex * ex + ey * ey) - r[i] - t * (r[i + 1] - r[i]);
                best = LV_MIN(best, d);
            }
            blend(l, px, py, best, color);
        }
    }
}

static void paint_line(layer_t *l, pt_t a, pt_t b, float r, uint32_t color)
{
    paint_stroke(l, a, (pt_t){(a.x + b.x) / 2, (a.y + b.y) / 2}, b, r, r, r, color);
}

/* ---- Parts ---- */

static layer_t *paint_tuft(void)
{
    layer_t *l = new_layer(515, 272, 732, 388);
    paint_stroke(l, (pt_t){532, 338}, (pt_t){561, 349}, (pt_t){579, 371}, 10, 10, 8, TUFT);
    paint_stroke(l, (pt_t){641, 290}, (pt_t){624, 316}, (pt_t){618, 351}, 10, 10, 8, TUFT);
    paint_stroke(l, (pt_t){714, 331}, (pt_t){685, 345}, (pt_t){664, 371}, 10, 10, 8, TUFT);
    return l;
}

static layer_t *paint_muzzle(void)
{
    layer_t *l = new_layer(362, 573, 888, 1023);
    paint_egg(l, 624.5f, 810, 260, 234, 209, 0, MUZZLE);
    /* Nose: two strokes narrowing towards the tip, and the line down to the mouth. */
    for (int side = -1; side <= 1; side += 2) {
        paint_stroke(l, (pt_t){627 + side * 34, 706}, (pt_t){627 + side * 17, 727}, (pt_t){627, 748},
                     28, 21, 13, DARK);
    }
    paint_ellipse(l, 627, 706, 60, 31, 0, DARK);
    paint_line(l, (pt_t){627, 748}, (pt_t){627, 793}, 13, DARK);
    paint_ellipse(l, 652, 696, 14, 9, 8, SAND);
    static const pt_t dots[] = {{456, 770}, {491, 748}, {531, 742}};
    for (int i = 0; i < 3; i++) {
        paint_ellipse(l, dots[i].x, dots[i].y, 9.5f, 9.5f, 0, SAND);
        paint_ellipse(l, MIRROR(dots[i].x) + 2, dots[i].y, 9.5f, 9.5f, 0, SAND);
    }
    return l;
}

static layer_t *paint_cheek(int side)
{
    float cx = side == 0 ? 247 : 1002;
    layer_t *l = new_layer(cx - 112, 640, cx + 112, 818);
    paint_ellipse(l, cx, 728.5f, 108.5f, 85.5f, 0, CHEEK);
    for (int i = 0; i < 3; i++) {
        float x = cx + (side == 0 ? -32 : -47) + 39.5f * i;
        paint_line(l, (pt_t){x + 8, 716}, (pt_t){x - 8, 746}, 8.5f, BLUSH);
    }
    paint_ellipse(l, side == 0 ? 198 : 1059, 688, 17, 11.5f, side == 0 ? -32 : 32, CREAM);
    return l;
}

/* Everything inside the open eye. Both eyes use the left one's. */
static layer_t *paint_eye_light(void)
{
    layer_t *l = new_layer(284, 456, 424, 640);
    paint_ellipse(l, 336, 497, 42, 31, -35, CREAM);
    paint_ellipse(l, 407, 532, 13, 13, 0, CREAM);
    paint_stroke(l, (pt_t){291, 580}, (pt_t){348, 618.5f}, (pt_t){405, 580}, 4, 14.5f, 4, AMBER);
    return l;
}

static layer_t *paint_lid(void)
{
    layer_t *l = new_layer(222, 508, 480, 620);
    paint_stroke(l, (pt_t){244, 529}, (pt_t){351, 584}, (pt_t){458, 529}, 17, 30.5f, 17, DARK);
    return l;
}

static layer_t *paint_brow(int side)
{
    pt_t a = {306, 411}, mid = {336, 388}, b = {376, 389};
    if (side == 1) {
        a.x = MIRROR(a.x), mid.x = MIRROR(mid.x), b.x = MIRROR(b.x);
    }
    float x0 = side == 0 ? 292 : MIRROR(390);
    layer_t *l = new_layer(x0, 370, x0 + 98, 425);
    paint_stroke(l, a, mid, b, 9.5f, 10.5f, 9.5f, DARK);
    return l;
}

/* The smile, opened to one of MOUTHS sizes. */
static layer_t *paint_mouth(int open)
{
    static const float drop[MOUTHS] = {0, 28, 46, 62, 84};
    float lift = 3 * open; /* the smile rises as it opens */
    layer_t *l = new_layer(525, MOUTH_TOP, 729, 948);
    pt_t left = {541, 825 - lift}, dip = {584, 858 - lift}, middle = {627, 833 - lift}, c;
    float radius;
    if (open > 0 && circle_through(left, dip, middle, &c, &radius)) {
        for (int py = 0; py < l->dsc.header.h; py++) {
            for (int px = 0; px < l->dsc.header.w; px++) {
                pt_t p = art_at(l, px, py);
                /* Only below the smile's line. */
                float dx = 627 - fabsf(p.x - 627) - c.x, r2 = radius * radius;
                if (p.y < c.y + sqrtf(LV_MAX(r2 - dx * dx, 0))) {
                    continue;
                }
                float u = (p.x - 627) / 57, v = LV_MAX(p.y - 850, 0) / drop[open];
                float lip = sqrtf(u * u + v * v);
                blend(l, px, py, (lip - 1) * LV_MIN(57, drop[open]), DARK);
                float ui = (p.x - 627) / 41, vi = LV_MAX(p.y - 850, 0) / LV_MAX(drop[open] - 12, 1);
                float in = sqrtf(ui * ui + vi * vi);
                blend(l, px, py, (in - 1) * LV_MIN(41, drop[open] - 12), TONGUE);
            }
        }
    }
    paint_stroke(l, left, dip, middle, 11.5f, 12, 12, DARK);
    paint_stroke(l, middle, (pt_t){670, dip.y}, (pt_t){713, left.y}, 12, 12, 11.5f, DARK);
    return l;
}

/* ---- Placing and moving ---- */

static lv_obj_t *add_layer(lv_obj_t *parent, layer_t *l, float shift)
{
    lv_obj_t *img = lv_image_create(parent);
    lv_image_set_src(img, &l->dsc);
    lv_obj_set_pos(img, lroundf(PX(l->x + shift)), lroundf(PX(l->y)));
    /* Let touches fall through to the screen. */
    lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return img;
}

static lv_obj_t *add_round(lv_obj_t *parent, int w, int h, int x, int y)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_radius(obj, LV_RADIUS_CIRCLE, 0);
    lv_obj_align(obj, LV_ALIGN_CENTER, x, y);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return obj;
}

static void set_drop(void *obj, int32_t y) { lv_obj_set_style_translate_y(obj, y, 0); }
static void set_glance(void *obj, int32_t x) { lv_obj_set_style_translate_x(obj, x, 0); }

static void set_eye(void *obj, int32_t h)
{
    int i = obj == s_eye[1];
    lv_obj_set_height(obj, h);
    lv_obj_set_flag(obj, LV_OBJ_FLAG_HIDDEN, h <= EYE_SHUT);
    lv_obj_set_flag(lv_obj_get_child(obj, 0), LV_OBJ_FLAG_HIDDEN, h < EYE_OPEN * 2 / 3);
    lv_obj_set_flag(s_lid[i], LV_OBJ_FLAG_HIDDEN, h > EYE_SHUT);
}

static void move_eye(int i, int height)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_eye[i]);
    lv_anim_set_exec_cb(&a, set_eye);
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
        lv_anim_set_exec_cb(&a, set_eye);
        lv_anim_set_values(&a, EYE_OPEN, EYE_SHUT);
        lv_anim_set_duration(&a, 80);
        lv_anim_set_reverse_duration(&a, 110);
        lv_anim_start(&a);
    }
}

/* While thinking, the eyes look up and wander from side to side. */
static void glance(bool on)
{
    for (int i = 0; i < 2; i++) {
        lv_anim_delete(s_eye[i], set_glance);
        set_glance(s_eye[i], 0);
        set_drop(s_eye[i], on ? -5 : 0);
        set_drop(s_brow[i], on ? -6 : 0);
        if (on) {
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, s_eye[i]);
            lv_anim_set_exec_cb(&a, set_glance);
            lv_anim_set_values(&a, -7, 7);
            lv_anim_set_duration(&a, 700);
            lv_anim_set_reverse_duration(&a, 700);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
            lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
            lv_anim_start(&a);
        }
    }
}

static void show_mouth(int open)
{
    if (open != s_mouth_now) {
        s_mouth_now = open;
        lv_image_set_src(s_mouth, s_mouths[open]);
    }
}

static void pip_set_mouth(int percent)
{
    percent = LV_CLAMP(0, percent, 100);
    show_mouth((percent * (MOUTHS - 1) + 50) / 100);
}

static void pip_set_state(pet_state_t state)
{
    s_state = state;
    bool awake = state != PET_ASLEEP && state != PET_PEEKING;
    move_eye(0, state == PET_ASLEEP ? EYE_SHUT : EYE_OPEN);
    move_eye(1, awake ? EYE_OPEN : EYE_SHUT);
    lv_obj_set_flag(s_brow[0], LV_OBJ_FLAG_HIDDEN, state == PET_ASLEEP);
    lv_obj_set_flag(s_brow[1], LV_OBJ_FLAG_HIDDEN, !awake);
    lv_obj_set_flag(s_ring, LV_OBJ_FLAG_HIDDEN, state != PET_LISTENING);
    glance(state == PET_THINKING);
    show_mouth(state == PET_LISTENING ? MOUTH_REST : 0);
}

static void pip_create(lv_obj_t *parent)
{
    lv_obj_set_style_bg_color(parent, lv_color_hex(FUR), 0);
    add_layer(parent, paint_tuft(), 0);

    layer_t *light = paint_eye_light(), *lid = paint_lid();
    for (int i = 0; i < 2; i++) {
        lv_obj_t *cheek = add_layer(parent, paint_cheek(i), 0);

        /* Slow breathing. */
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, cheek);
        lv_anim_set_exec_cb(&a, set_drop);
        lv_anim_set_values(&a, -3, 3);
        lv_anim_set_duration(&a, 2100);
        lv_anim_set_reverse_duration(&a, 2100);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_start(&a);
    }
    add_layer(parent, paint_muzzle(), 0);

    for (int i = 0; i < 2; i++) {
        s_eye[i] = add_round(parent, EYE_W, EYE_SHUT, i == 0 ? -104 : 96, -31);
        lv_obj_set_style_bg_color(s_eye[i], lv_color_hex(DARK), 0);
        lv_obj_set_style_bg_opa(s_eye[i], LV_OPA_COVER, 0);
        lv_obj_t *img = add_layer(s_eye[i], light, 0);
        lv_obj_align(img, LV_ALIGN_CENTER, lroundf(PX(354 - 348)), lroundf(PX(548 - 544)));
        s_lid[i] = add_layer(parent, lid, i == 0 ? 0 : 551);
        s_brow[i] = add_layer(parent, paint_brow(i), 0);
    }

    for (int i = 0; i < MOUTHS; i++) {
        s_mouths[i] = &paint_mouth(i)->dsc;
    }
    s_mouth = lv_image_create(parent);
    lv_image_set_src(s_mouth, s_mouths[0]);
    lv_obj_set_pos(s_mouth, lroundf(PX(525)), lroundf(PX(MOUTH_TOP)));
    lv_obj_remove_flag(s_mouth, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    s_ring = add_round(parent, 462, 462, 0, 0);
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
