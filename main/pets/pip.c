/* Pip, a sleepy capybara. The whole round screen is the face.
 *
 * The face is drawn from shapes measured on the 1254 x 1254 reference pictures, so all
 * "art" coordinates below are pixels in those pictures. Each moving part is painted once
 * into a small transparent image at start-up. Only small parts move, so little is redrawn;
 * the exception is the listening face with its big eyes. */
#include "pet.h"
#include "glass.h"

#include <math.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define IMAGE_ALLOC(n) heap_caps_malloc(n, MALLOC_CAP_SPIRAM)
#define IMAGE_FREE(p)  heap_caps_free(p)
#else
#define IMAGE_ALLOC(n) lv_malloc(n) /* preview on a computer */
#define IMAGE_FREE(p)  lv_free(p)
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
#define HEART_TOP  0xFD9BA6
#define HEART      0xFA5264
#define HEART_LOW  0xDC2A42
#define HEART_EDGE 0xCE2039
#define HEART_GLOW 0xFF9A6C

#define ART        1254
#define SCREEN     466
#define PX(art)    ((art) * s_scale) /* a size */
#define AT(art)    (SCREEN / 2.0f + ((art) - ART / 2.0f) * s_scale) /* a position */
#define MIRROR(x)  (1251 - (x)) /* the pictures are symmetrical about x = 625.5 */

#define EYE_W      74
#define EYE_OPEN   78
#define EYE_WIDE_W 81 /* surprised */
#define EYE_WIDE   85
#define EYE_SHUT   14 /* at this height the closed lid takes over */

#define MOUTHS     5  /* 0 is closed */
#define MOUTH_O    MOUTHS /* surprised, stored after the others */
#define MOUTH_LOVE (MOUTHS + 1) /* tongue out */
#define MOUTH_TOP  792
#define YAWNS      4   /* sizes of the yawning mouth */
#define HAIRS      3
#define HAIR_POSES 7   /* from leaning left to leaning right */
#define HAIR_LEAN  0.22f /* radians, at the tip */
#define SNIFF      -4  /* the nose goes up this many pixels */

/* The listening picture is made for a square; at this size all of it is on the round screen.
 * Hair, nose and glowing cheeks are the usual ones, moved by this many pixels. */
#define LISTEN_ZOOM   0.94f
#define LISTEN_HAIR   -53
#define LISTEN_NOSE   20
#define LISTEN_CHEEK  22
#define LISTEN_MUZZLE 31
#define POP_MS        420 /* the parts grow and slide into place, a little too far at first */
#define SHRINK_MS     240 /* and back again; it slows down the recogniser */
#define FADE_MS       260 /* then the colours change */
#define LISTEN_BROW   -62
#define GAZE_X        12 /* the big eyes look this far to the side, pixels */
#define GAZE_Y        8
#define SHINE         60 /* the light in them moves this much further, percent */

typedef struct {
    float x, y;
} pt_t;

enum { BROW_NORMAL, BROW_SURPRISED, BROW_LOVE, BROWS };

static float s_scale = (float)SCREEN / ART;
static lv_obj_t *s_eye[2], *s_lid[2], *s_brow[2], *s_mouth, *s_muzzle;
static lv_image_dsc_t *s_mouths[MOUTHS + 2];
static lv_image_dsc_t *s_lights[2], *s_brows[3][2]; /* [BROW_...][side] */
static lv_obj_t *s_heart[2], *s_sparkles[2], *s_cheek[2], *s_glow_cheek[2];
static lv_obj_t *s_nose, *s_hair[HAIRS];
static lv_image_dsc_t *s_hairs[HAIRS][HAIR_POSES];
/* Only on the listening face. The light is inside the eye. */
static lv_obj_t *s_big_eye[2], *s_big_light[2], *s_big_lid[2], *s_big_brow[2];
static lv_obj_t *s_big_muzzle, *s_big_mouth, *s_waves;
static lv_point_t s_gaze, s_gaze_from, s_gaze_to;
static lv_timer_t *s_look, *s_sniff;
static bool s_big_shown; /* the listening face, also while it shrinks back */
static int s_pop;        /* how far it has grown: 0 to 256 and briefly beyond */
static lv_obj_t *s_yawn;
static lv_image_dsc_t *s_yawns[YAWNS];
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

/* Store a finished layer in 3 bytes per pixel instead of 4. The screen has few shades: for
 * parts with soft shading, `soft` hides the steps between them in a fine pattern. Every
 * layer must be packed, because sdkconfig.defaults leaves out the drawing of 4-byte ones. */
static layer_t *pack_as(layer_t *l, bool soft)
{
    size_t n = (size_t)l->dsc.header.w * l->dsc.header.h;
    uint8_t *data = IMAGE_ALLOC(n * 3), *alpha = data + n * 2;
    LV_ASSERT_MALLOC(data);
    for (size_t i = 0; i < n; i++) {
        const uint8_t *p = l->data + i * 4; /* blue, green, red, alpha */
        static const uint8_t pattern[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
        int add = soft ? pattern[i / l->dsc.header.w % 4][i % l->dsc.header.w % 4] : 8;
        int red = LV_MIN(p[2] + add / 2, 255), green = LV_MIN(p[1] + add / 4, 255), blue = LV_MIN(p[0] + add / 2, 255);
        uint16_t c = (red >> 3) << 11 | (green >> 2) << 5 | blue >> 3;
        memcpy(data + i * 2, &c, 2);
        alpha[i] = p[3];
    }
    IMAGE_FREE(l->data);
    l->data = data;
    l->dsc.header.cf = LV_COLOR_FORMAT_RGB565A8;
    l->dsc.header.stride = l->dsc.header.w * 2;
    l->dsc.data_size = n * 3;
    l->dsc.data = data;
    return l;
}

static layer_t *pack(layer_t *l) { return pack_as(l, true); }
static layer_t *pack_flat(layer_t *l) { return pack_as(l, false); }

/* The art position of a pixel's centre. */
static pt_t art_at(const layer_t *l, int px, int py)
{
    return (pt_t){l->x + (px + 0.5f) / s_scale, l->y + (py + 0.5f) / s_scale};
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

/* Distance to two circles and the straight sides that touch both. */
static float cone_distance(pt_t p, pt_t a, float ra, pt_t b, float rb)
{
    float dx = b.x - a.x, dy = b.y - a.y, len = sqrtf(dx * dx + dy * dy);
    float sn = (ra - rb) / len, cs = sqrtf(1 - sn * sn);
    float ex = p.x - a.x, ey = p.y - a.y;
    float along = (ex * dx + ey * dy) / len, away = fabsf(ex * dy - ey * dx) / len;
    float k = along * cs - away * sn;
    if (k < 0) {
        return sqrtf(away * away + along * along) - ra;
    }
    if (k > cs * len) {
        return sqrtf(away * away + (along - len) * (along - len)) - rb;
    }
    return away * cs + along * sn - ra;
}

/* From colour a (t = 0) to b (t = 1). */
static uint32_t mix(uint32_t a, uint32_t b, float t)
{
    uint32_t out = 0;
    t = LV_CLAMP(0.0f, t, 1.0f);
    for (int shift = 0; shift < 24; shift += 8) {
        float from = (a >> shift) & 0xFF, to = (b >> shift) & 0xFF;
        out |= (uint32_t)(from + (to - from) * t + 0.5f) << shift;
    }
    return out;
}

static void paint_line(layer_t *l, pt_t a, pt_t b, float r, uint32_t color)
{
    paint_stroke(l, a, (pt_t){(a.x + b.x) / 2, (a.y + b.y) / 2}, b, r, r, r, color);
}

/* ---- Parts ---- */

static pt_t turned(pt_t p, pt_t about, float angle)
{
    float x = p.x - about.x, y = p.y - about.y, c = cosf(angle), n = sinf(angle);
    return (pt_t){about.x + x * c - y * n, about.y + x * n + y * c};
}

/* One hair, bent from its root. All poses of a hair have the same size and place. */
static layer_t *paint_hair(int hair, int pose)
{
    static const pt_t hairs[HAIRS][3] = { /* tip, middle, root */
        {{532, 338}, {561, 349}, {579, 371}},
        {{641, 290}, {624, 316}, {618, 351}},
        {{714, 331}, {685, 345}, {664, 371}},
    };
    pt_t tip = hairs[hair][0], mid = hairs[hair][1], root = hairs[hair][2];
    layer_t *l = new_layer(LV_MIN(tip.x, root.x) - 28, tip.y - 26, LV_MAX(tip.x, root.x) + 28, root.y + 17);
    float lean = HAIR_LEAN * (2.0f * pose / (HAIR_POSES - 1) - 1);
    paint_stroke(l, turned(tip, root, lean), turned(mid, root, lean / 2), root, 10, 10, 8, TUFT);
    return pack_flat(l);
}

static layer_t *paint_nose(void)
{
    layer_t *l = new_layer(560, 668, 694, 766);
    /* Two strokes narrowing towards the tip. */
    for (int side = -1; side <= 1; side += 2) {
        paint_stroke(l, (pt_t){627 + side * 34, 706}, (pt_t){627 + side * 17, 727}, (pt_t){627, 748},
                     28, 21, 13, DARK);
    }
    paint_ellipse(l, 627, 706, 60, 31, 0, DARK);
    paint_ellipse(l, 652, 696, 14, 9, 8, SAND);
    return pack_flat(l);
}

static layer_t *paint_muzzle(void)
{
    layer_t *l = new_layer(362, 573, 888, 1023);
    paint_egg(l, 624.5f, 810, 260, 234, 209, 0, MUZZLE);
    /* The line from the nose to the mouth. It starts behind the nose, which moves. */
    paint_line(l, (pt_t){627, 738}, (pt_t){627, 793}, 13, DARK);
    static const pt_t dots[] = {{456, 770}, {491, 748}, {531, 742}};
    for (int i = 0; i < 3; i++) {
        paint_ellipse(l, dots[i].x, dots[i].y, 9.5f, 9.5f, 0, SAND);
        paint_ellipse(l, MIRROR(dots[i].x) + 2, dots[i].y, 9.5f, 9.5f, 0, SAND);
    }
    return pack_flat(l);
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
    return pack_flat(l);
}

/* Everything inside the open eye. Both eyes use the left one's. Both kinds have the same
 * centre, so one can replace the other. */
static layer_t *paint_eye_light(bool wide)
{
    if (wide) {
        layer_t *l = new_layer(277, 452, 431, 644);
        paint_ellipse(l, 331, 492, 46, 34, -35, CREAM);
        paint_ellipse(l, 411, 532, 14.5f, 14.5f, 0, CREAM);
        paint_stroke(l, (pt_t){284, 583}, (pt_t){347, 624.5f}, (pt_t){410, 583}, 5, 15.5f, 5, AMBER);
        return pack_flat(l);
    }
    layer_t *l = new_layer(284, 456, 424, 640);
    paint_ellipse(l, 336, 497, 42, 31, -35, CREAM);
    paint_ellipse(l, 407, 532, 13, 13, 0, CREAM);
    paint_stroke(l, (pt_t){291, 580}, (pt_t){348, 618.5f}, (pt_t){405, 580}, 4, 14.5f, 4, AMBER);
    return pack_flat(l);
}

static layer_t *paint_lid(void)
{
    layer_t *l = new_layer(222, 508, 480, 620);
    paint_stroke(l, (pt_t){244, 529}, (pt_t){351, 584}, (pt_t){458, 529}, 17, 30.5f, 17, DARK);
    return pack_flat(l);
}

static layer_t *paint_brow(int side, int kind)
{
    pt_t a = {306, 411}, mid = {336, 388}, b = {376, 389};
    float r = 9.5f;
    if (kind == BROW_SURPRISED) {
        a = (pt_t){297, 371}, mid = (pt_t){348, 335}, b = (pt_t){394, 354};
        r = 11;
    } else if (kind == BROW_LOVE) {
        a = (pt_t){308, 393}, mid = (pt_t){349, 368}, b = (pt_t){385, 381};
        r = 6.5f;
    }
    if (side == 1) {
        a.x = MIRROR(a.x), mid.x = MIRROR(mid.x), b.x = MIRROR(b.x);
    }
    float x0 = side == 0 ? 282 : MIRROR(410);
    layer_t *l = new_layer(x0, 320, x0 + 128, 425);
    paint_stroke(l, a, mid, b, r, r + 1, r, DARK);
    return pack_flat(l);
}

/* A glossy heart. Shapes are those of the left eye's heart; `place` maps a pixel to them, so
 * the same heart can be mirrored, or small and tilted. */
typedef struct {
    pt_t centre;    /* where the heart's middle goes */
    float scale, deg;
    bool mirrored;
} place_t;

static void paint_heart(layer_t *l, place_t at, bool glow)
{
    const pt_t middle = {355, 570}, big = {304, 544}, small = {417, 532}, tip = {383, 692};
    float cs = cosf(at.deg * 0.0174533f), sn = sinf(at.deg * 0.0174533f);
    for (int py = 0; py < l->dsc.header.h; py++) {
        for (int px = 0; px < l->dsc.header.w; px++) {
            pt_t p = art_at(l, px, py);
            float dx = (p.x - at.centre.x) / at.scale, dy = (p.y - at.centre.y) / at.scale;
            dx = at.mirrored ? -dx : dx;
            pt_t q = {middle.x + dx * cs + dy * sn, middle.y + dy * cs - dx * sn};
            float d = LV_MIN(cone_distance(q, big, 98, tip, 11), cone_distance(q, small, 88, tip, 11));
            blend(l, px, py, d * at.scale, HEART_EDGE);

            uint32_t color = q.y < 560 ? mix(HEART_TOP, HEART, (q.y - 450) / 110)
                                       : mix(HEART, HEART_LOW, (q.y - 560) / 110);
            if (glow) { /* light caught along the lower rim, fading out towards the sides */
                float side = fabsf(q.x - 370) / 118;
                float rim = 659 - 66 * (sqrtf(side * side + 0.012f) - 0.11f);
                float off = (q.y - rim) / (q.y > rim ? 7 : 17);
                color = mix(color, HEART_GLOW, expf(-off * off) * LV_CLAMP(0.0f, (1 - side) * 1.8f, 1.0f));
            }
            blend(l, px, py, (d + 8) * at.scale, color);
        }
    }
}

/* A four-pointed sparkle. */
static void paint_star(layer_t *l, float cx, float cy, float size)
{
    lv_area_t box = touched(l, cx - size, cy - size, cx + size, cy + size);
    for (int py = box.y1; py <= box.y2; py++) {
        for (int px = box.x1; px <= box.x2; px++) {
            pt_t p = art_at(l, px, py);
            float k = powf(fabsf(p.x - cx) / size, 0.62f) + powf(fabsf(p.y - cy) / size, 0.62f);
            blend(l, px, py, (k - 1) * size * 0.6f, CREAM);
        }
    }
}

static layer_t *paint_heart_eye(int side)
{
    float x = side == 0 ? 0 : 530; /* the light falls from the same side on both */
    layer_t *l = side == 0 ? new_layer(202, 440, 509, 708) : new_layer(MIRROR(509), 440, MIRROR(202), 708);
    paint_heart(l, (place_t){{side == 0 ? 355 : MIRROR(355), 570}, 1, 0, side == 1}, true);
    paint_ellipse(l, 290 + x, 511, 51, 29, -38, CREAM);
    paint_ellipse(l, 428 + x, 482, 12, 11, 0, CREAM);
    paint_ellipse(l, 452 + x, 518, 7, 7, 0, 0xFECAB0);
    paint_star(l, 417 + x, 549, 23);
    return pack(l);
}

/* A small heart and two sparkles beside each eye. */
static layer_t *paint_sparkles(int side)
{
    layer_t *l = side == 0 ? new_layer(104, 418, 194, 578) : new_layer(MIRROR(196), 418, MIRROR(104), 578);
    float x = side == 0 ? 141 : 1114;
    paint_heart(l, (place_t){{x, 501}, 0.2f, -14, side == 1}, false);
    paint_ellipse(l, side == 0 ? 126 : 1101, 492, 6, 4, -35, CREAM);
    paint_star(l, side == 0 ? 171 : 1083, 441, 20);
    paint_star(l, side == 0 ? 162 : 1081, 558, 15);
    return pack(l);
}

static layer_t *paint_glowing_cheek(int side)
{
    float cx = side == 0 ? 254 : 985, cy = 733, rx = side == 0 ? 117 : 122, ry = 104;
    layer_t *l = new_layer(cx - rx - 3, cy - ry - 3, cx + rx + 3, cy + ry + 3);
    for (int py = 0; py < l->dsc.header.h; py++) {
        for (int px = 0; px < l->dsc.header.w; px++) {
            pt_t p = art_at(l, px, py);
            float u = (p.x - cx) / rx, v = (p.y - cy) / ry, k = sqrtf(u * u + v * v);
            uint32_t color = mix(0xFDBDB8, 0xFD8983, (v + 0.9f) / 1.2f);
            color = mix(color, 0xFEB08E, (k - 0.7f) / 0.3f * LV_CLAMP(0.0f, v + 0.4f, 1.0f));
            blend(l, px, py, (k - 1) * ry, color);
        }
    }
    for (int i = 0; i < 3; i++) {
        float x = (side == 0 ? 222 : 939) + 40 * i;
        paint_line(l, (pt_t){x + 10, 710}, (pt_t){x - 10, 742}, 8, 0xF9605B);
    }
    paint_ellipse(l, side == 0 ? 209 : 1038, side == 0 ? 680 : 677, 23, 14, side == 0 ? -28 : 28, CREAM);
    return pack(l);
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
    return pack_flat(l);
}

/* The round mouth of surprise, in the same place as the smile. */
static layer_t *paint_round_mouth(void)
{
    layer_t *l = new_layer(525, MOUTH_TOP, 729, 948);
    paint_ellipse(l, 625, 880, 53, 61, 0, DARK);
    pt_t c;
    float radius;
    if (circle_through((pt_t){589, 906}, (pt_t){625, 891}, (pt_t){661, 906}, &c, &radius)) {
        for (int py = 0; py < l->dsc.header.h; py++) {
            for (int px = 0; px < l->dsc.header.w; px++) {
                pt_t p = art_at(l, px, py);
                float u = (p.x - 625) / 42, v = (p.y - 880) / 50, dx = p.x - c.x, dy = p.y - c.y;
                float mouth = (sqrtf(u * u + v * v) - 1) * 45, tongue = sqrtf(dx * dx + dy * dy) - radius;
                blend(l, px, py, LV_MAX(mouth, tongue), TONGUE);
            }
        }
    }
    return pack_flat(l);
}

/* The closed smile with the tongue out. */
static layer_t *paint_tongue_mouth(void)
{
    layer_t *l = new_layer(525, MOUTH_TOP, 729, 948);
    paint_ellipse(l, 625, 862, 38, 42, 0, 0xC93A45);
    paint_ellipse(l, 625, 861, 32, 36, 0, 0xFC858C);
    paint_stroke(l, (pt_t){625, 850}, (pt_t){625, 862}, (pt_t){625, 878}, 6, 4, 1, 0xF0606B);
    /* Clear what shows above the smile's line. */
    pt_t c;
    float radius;
    const pt_t left = {541, 828}, dip = {583, 852}, middle = {625, 832};
    if (circle_through(left, dip, middle, &c, &radius)) {
        for (int py = 0; py < l->dsc.header.h; py++) {
            for (int px = 0; px < l->dsc.header.w; px++) {
                pt_t p = art_at(l, px, py);
                float dx = 625 - fabsf(p.x - 625) - c.x;
                if (p.y < c.y + sqrtf(LV_MAX(radius * radius - dx * dx, 0))) {
                    memset(l->data + ((size_t)py * l->dsc.header.w + px) * 4, 0, 4);
                }
            }
        }
    }
    paint_stroke(l, left, dip, middle, 9, 11, 11, DARK);
    paint_stroke(l, middle, (pt_t){667, dip.y}, (pt_t){708, left.y}, 11, 11, 9, DARK);
    return pack_flat(l);
}

/* A yawn, opened to one of YAWNS sizes. */
static layer_t *paint_yawn(int size)
{
    const float rx = 34 + 9 * size, ry = 24 + 17 * size, cy = 803 + ry;
    layer_t *l = new_layer(558, 797, 696, 960);
    paint_ellipse(l, 627, cy, rx, ry, 0, DARK);
    for (int py = 0; py < l->dsc.header.h; py++) {
        for (int px = 0; px < l->dsc.header.w; px++) {
            pt_t p = art_at(l, px, py);
            float u = (p.x - 627) / (rx - 10), v = (p.y - cy) / (ry - 10);
            float a = (p.x - 627) / (rx - 8), b = (p.y - cy - ry * 0.75f) / (ry * 0.62f);
            float mouth = (sqrtf(u * u + v * v) - 1) * (ry - 10), tongue = (sqrtf(a * a + b * b) - 1) * ry * 0.62f;
            blend(l, px, py, LV_MAX(mouth, tongue), TONGUE);
        }
    }
    return pack(l);
}

/* ---- Parts of the listening face, in its own picture's coordinates ---- */

#define BIG_EYE_X 352
#define BIG_EYE_Y 510
#define BIG_EYE_RIGHT 541 /* the right eye is this much further right */

static layer_t *paint_big_eye(void)
{
    const float rx = 232, ry = 237;
    layer_t *l = new_layer(BIG_EYE_X - rx - 3, BIG_EYE_Y - ry - 3, BIG_EYE_X + rx + 3, BIG_EYE_Y + ry + 3);
    for (int py = 0; py < l->dsc.header.h; py++) {
        for (int px = 0; px < l->dsc.header.w; px++) {
            pt_t p = art_at(l, px, py);
            float u = (p.x - BIG_EYE_X) / rx, v = (p.y - BIG_EYE_Y) / ry, k = sqrtf(u * u + v * v);
            uint32_t color = mix(0x431400, 0x6C2911, (k - 0.7f) / 0.14f);
            /* Light on the upper rim, and a glow around the amber below. */
            color = mix(color, 0x96503F, LV_CLAMP(0.0f, (k - 0.7f) / 0.2f, 1.0f) * LV_CLAMP(0.0f, -v * 0.9f - u * 0.5f, 0.75f));
            float glow = (k - 0.84f) / 0.09f;
            color = mix(color, 0xC96A08, expf(-glow * glow) * LV_CLAMP(0.0f, (v - 0.45f) * 1.6f, 0.8f));
            blend(l, px, py, (k - 1) * rx, color);
        }
    }
    return pack(l);
}

static layer_t *paint_big_light(void)
{
    layer_t *l = new_layer(172, 290, 540, 718);
    paint_stroke(l, (pt_t){195, 547}, (pt_t){356, 669}, (pt_t){517, 547}, 13, 36, 13, AMBER);
    for (int py = 0; py < l->dsc.header.h; py++) { /* brighter towards the lower edge */
        for (int px = 0; px < l->dsc.header.w; px++) {
            uint8_t *q = l->data + ((size_t)py * l->dsc.header.w + px) * 4;
            if (q[3]) {
                pt_t p = art_at(l, px, py);
                float out = (hypotf(p.x - 356, p.y - 530) - 108) / 64;
                float t = LV_CLAMP(0.0f, out, 1.0f) * LV_CLAMP(0.0f, (p.y - 545) / 120, 1.0f);
                uint32_t c = t < 0.6f ? mix(0xD27200, 0xF7A818, t / 0.6f) : mix(0xF7A818, 0xFFEA48, (t - 0.6f) / 0.4f);
                q[0] = c, q[1] = c >> 8, q[2] = c >> 16;
            }
        }
    }
    paint_ellipse(l, 299, 397, 127, 76, -35, CREAM);
    paint_ellipse(l, 280, 378, 84, 46, -35, 0xFFF6EA);
    paint_ellipse(l, 495, 412, 26.5f, 26.5f, 0, CREAM);
    paint_star(l, 447, 486, 40);
    return pack(l);
}

static layer_t *paint_big_lid(void)
{
    layer_t *l = new_layer(150, 500, 554, 660);
    paint_stroke(l, (pt_t){180, 530}, (pt_t){352, 606}, (pt_t){524, 530}, 20, 36, 20, DARK);
    return pack(l);
}

static layer_t *paint_big_brow(int side)
{
    layer_t *l = side == 0 ? new_layer(236, 152, 434, 246) : new_layer(815, 152, 1017, 246);
    if (side == 0) {
        paint_stroke(l, (pt_t){254, 226}, (pt_t){346, 176}, (pt_t){416, 200}, 13, 19, 13, DARK);
    } else {
        paint_stroke(l, (pt_t){832, 200}, (pt_t){904, 176}, (pt_t){998, 226}, 13, 19, 13, DARK);
    }
    return pack(l);
}

static layer_t *paint_big_muzzle(void)
{
    const float cx = 617, cy = 898, rx = 276, ry = 227;
    layer_t *l = new_layer(cx - rx - 3, cy - ry - 3, cx + rx + 3, cy + ry + 3);
    for (int py = 0; py < l->dsc.header.h; py++) {
        for (int px = 0; px < l->dsc.header.w; px++) {
            pt_t p = art_at(l, px, py);
            float u = (p.x - cx) / rx, v = (p.y - cy) / ry, k = sqrtf(u * u + v * v);
            blend(l, px, py, (k - 1) * ry, mix(0xE59A78, 0xCF7F62, (k - 0.55f) * LV_CLAMP(0.0f, 0.7f + v + u * 0.4f, 1.5f)));
        }
    }
    /* From behind the nose down to the mouth. */
    paint_line(l, (pt_t){622, 800}, (pt_t){622, 851}, 14, DARK);
    static const pt_t dots[] = {{440, 839}, {480, 816}, {523, 807}, {724, 807}, {768, 816}, {806, 840}};
    for (int i = 0; i < 6; i++) {
        paint_ellipse(l, dots[i].x, dots[i].y, 10.5f, 10.5f, 0, CREAM);
    }
    return pack(l);
}

static layer_t *paint_big_mouth(void)
{
    layer_t *l = new_layer(553, 871, 685, 1047);
    paint_ellipse(l, 619, 959, 63.5f, 85.5f, 0, 0x561D08);
    for (int py = 0; py < l->dsc.header.h; py++) {
        for (int px = 0; px < l->dsc.header.w; px++) {
            pt_t p = art_at(l, px, py);
            float u = (p.x - 619) / 53, v = (p.y - 959) / 76;
            float a = (p.x - 620) / 53, b = (p.y - 1012) / 50;
            float mouth = (sqrtf(u * u + v * v) - 1) * 60, tongue = (sqrtf(a * a + b * b) - 1) * 51;
            blend(l, px, py, LV_MAX(mouth, tongue), 0xFD8B86);
        }
    }
    return pack(l);
}

/* Two small arcs beside the brow: Pip hears something. */
static layer_t *paint_waves(void)
{
    layer_t *l = new_layer(985, 108, 1090, 213);
    paint_stroke(l, (pt_t){997, 151}, (pt_t){1030, 168}, (pt_t){1043, 200}, 9, 9, 9, CREAM);
    paint_stroke(l, (pt_t){1029, 121}, (pt_t){1064, 141}, (pt_t){1077, 173}, 9, 9, 9, CREAM);
    return pack(l);
}

/* ---- Placing and moving ---- */

static lv_obj_t *add_layer(lv_obj_t *parent, layer_t *l, float shift)
{
    lv_obj_t *img = lv_image_create(parent);
    lv_image_set_src(img, &l->dsc);
    lv_obj_set_pos(img, lroundf(AT(l->x + shift)), lroundf(AT(l->y)));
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

/* These faces have eyes of their own. */
static bool usual_eyes(void) { return s_state != PET_LOVE && !s_big_shown; }

static void set_eye(void *obj, int32_t h)
{
    int i = obj == s_eye[1];
    lv_obj_set_height(obj, h);
    lv_obj_set_flag(obj, LV_OBJ_FLAG_HIDDEN, h <= EYE_SHUT || !usual_eyes());
    lv_obj_set_flag(lv_obj_get_child(obj, 0), LV_OBJ_FLAG_HIDDEN, h < EYE_OPEN * 2 / 3);
    lv_obj_set_flag(s_lid[i], LV_OBJ_FLAG_HIDDEN, h > EYE_SHUT || !usual_eyes());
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

static void shut_big_eyes(void *unused, int32_t shut)
{
    for (int i = 0; i < 2; i++) {
        lv_obj_set_flag(s_big_eye[i], LV_OBJ_FLAG_HIDDEN, !s_big_shown || shut);
        lv_obj_set_flag(s_big_lid[i], LV_OBJ_FLAG_HIDDEN, !s_big_shown || !shut);
    }
}

static void blink(lv_timer_t *t)
{
    lv_timer_set_period(t, lv_rand(2200, 6000));
    if (s_state == PET_LISTENING) {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, s_big_lid);
        lv_anim_set_exec_cb(&a, shut_big_eyes);
        lv_anim_set_values(&a, 1, 0);
        lv_anim_set_duration(&a, 130);
        lv_anim_set_path_cb(&a, lv_anim_path_step);
        lv_anim_start(&a);
        return;
    }
    if (s_state != PET_SPEAKING) {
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

static void slide(lv_obj_t *obj, int y)
{
    int from = lv_obj_get_style_translate_y(obj, 0);
    lv_anim_delete(obj, set_drop);
    if (from != y) {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, obj);
        lv_anim_set_exec_cb(&a, set_drop);
        lv_anim_set_values(&a, from, y);
        lv_anim_set_duration(&a, 160);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
        lv_anim_start(&a);
    }
}

/* Rests at one side, then moves quickly to the other. */
static int32_t dart(const lv_anim_t *a)
{
    int32_t part = 1024 * a->act_time / a->duration;
    int32_t k = LV_CLAMP(0, (part - 800) * 1024 / 224, 1024);
    return a->start_value + (a->end_value - a->start_value) * k / 1024;
}

/* While thinking, the eyes look up and glance from side to side. */
static void glance(bool on)
{
    for (int i = 0; i < 2; i++) {
        lv_anim_delete(s_eye[i], set_glance);
        set_glance(s_eye[i], 0);
        slide(s_eye[i], on ? -5 : 0);
        slide(s_brow[i], on ? -6 : 0);
        if (on) {
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, s_eye[i]);
            lv_anim_set_exec_cb(&a, set_glance);
            lv_anim_set_values(&a, -7, 7);
            lv_anim_set_duration(&a, 900);
            lv_anim_set_reverse_duration(&a, 900);
            lv_anim_set_path_cb(&a, dart);
            lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
            lv_anim_start(&a);
        }
    }
}

static void set_opa(void *obj, int32_t opa) { lv_obj_set_style_image_opa(obj, opa, 0); }

static void repeat(lv_obj_t *obj, lv_anim_exec_xcb_t set, int from, int to, int there, int back)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_exec_cb(&a, set);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, there);
    lv_anim_set_reverse_duration(&a, back);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}

static void set_hair(void *obj, int32_t pose)
{
    for (int i = 0; i < HAIRS; i++) {
        if (obj == s_hair[i] && lv_image_get_src(obj) != s_hairs[i][pose]) {
            lv_image_set_src(obj, s_hairs[i][pose]);
        }
    }
}

/* Where the big eyes and their brows are now. Fully shrunk, they are where the usual ones
 * are. */
static void place_big_eyes(void)
{
    static const lv_point_t home[2] = {{-8, 10}, {3, 10}};
    int back = 256 - s_pop;
    for (int i = 0; i < 2; i++) {
        set_glance(s_big_eye[i], s_gaze.x + home[i].x * back / 256);
        set_drop(s_big_eye[i], s_gaze.y + home[i].y * back / 256);
        set_glance(s_big_light[i], s_gaze.x * SHINE / 100);
        set_drop(s_big_light[i], s_gaze.y * SHINE / 100);
        set_drop(s_big_brow[i], s_gaze.y / 2 - LISTEN_BROW * back / 256);
    }
}

/* The big eyes on their way from s_gaze_from to s_gaze_to, t = 0 to 256. */
static void set_gaze(void *unused, int32_t t)
{
    s_gaze.x = s_gaze_from.x + (s_gaze_to.x - s_gaze_from.x) * t / 256;
    s_gaze.y = s_gaze_from.y + (s_gaze_to.y - s_gaze_from.y) * t / 256;
    place_big_eyes();
}

static void move_gaze(lv_point_t to, int ms)
{
    s_gaze_from = s_gaze;
    s_gaze_to = to;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &s_gaze);
    lv_anim_set_exec_cb(&a, set_gaze);
    lv_anim_set_values(&a, 0, 256);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

/* While listening, the eyes dart from place to place and rest there for a moment. */
static void look(lv_timer_t *t)
{
    static const lv_point_t places[] = {{0, 0}, {-GAZE_X, -2}, {GAZE_X, -2}, {-GAZE_X * 3 / 4, -GAZE_Y},
                                        {GAZE_X * 3 / 4, -GAZE_Y}, {0, -GAZE_Y}, {-GAZE_X / 2, GAZE_Y / 2}};
    enum { PLACES = sizeof(places) / sizeof(places[0]) };
    static int at;
    at = (at + lv_rand(1, PLACES - 1)) % PLACES; /* always somewhere else */
    lv_timer_set_period(t, lv_rand(450, 1100));
    move_gaze(places[at], 170);
}

/* Now and then the nose twitches twice; more rarely and more softly in its sleep. */
static void sniff(lv_timer_t *t)
{
    bool asleep = s_state == PET_ASLEEP;
    int rest = s_big_shown ? LISTEN_NOSE : 0;
    lv_timer_set_period(t, asleep ? lv_rand(5000, 9000) : lv_rand(1800, 4200));
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_nose);
    lv_anim_set_exec_cb(&a, set_drop);
    lv_anim_set_values(&a, rest, rest + (asleep ? SNIFF / 2 : SNIFF));
    lv_anim_set_duration(&a, asleep ? 260 : 90);
    lv_anim_set_reverse_duration(&a, asleep ? 420 : 130);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_set_repeat_count(&a, 2);
    lv_anim_start(&a);
}

/* Beating hearts instead of eyes, and twinkling sparkles. */
static void show_love(bool on)
{
    for (int i = 0; i < 2; i++) {
        lv_obj_set_flag(s_heart[i], LV_OBJ_FLAG_HIDDEN, !on);
        lv_obj_set_flag(s_sparkles[i], LV_OBJ_FLAG_HIDDEN, !on);
        lv_anim_delete(s_heart[i], set_drop);
        lv_anim_delete(s_sparkles[i], set_opa);
        if (on) {
            repeat(s_heart[i], set_drop, 0, -5, 260, 420);
            repeat(s_sparkles[i], set_opa, LV_OPA_COVER, LV_OPA_30, 500 + 150 * i, 500);
        }
    }
}

/* The listening face on its way from the usual one, t = 0 to 256 and briefly beyond. */
static void set_pop(void *unused, int32_t t)
{
    s_pop = t;
    place_big_eyes();
    int brows = 120 + (LV_SCALE_NONE - 120) * t / 256;
    int eyes = 118 + (LV_SCALE_NONE - 118) * t / 256; /* from the size of the usual eyes */
    int small = 90 + (LV_SCALE_NONE - 90) * t / 256;
    for (int i = 0; i < 2; i++) {
        lv_image_set_scale(s_big_eye[i], eyes);
        lv_image_set_scale(s_big_light[i], eyes);
        lv_image_set_scale(s_big_brow[i], brows);
        set_drop(s_glow_cheek[i], LISTEN_CHEEK * t / 256);
    }
    lv_image_set_scale(s_big_mouth, small);
    lv_image_set_scale(s_waves, small);
    set_drop(s_big_mouth, LISTEN_MUZZLE * (t - 256) / 256);
    set_drop(s_big_muzzle, LISTEN_MUZZLE * (t - 256) / 256);
    set_drop(s_nose, LISTEN_NOSE * t / 256);
    for (int i = 0; i < HAIRS; i++) {
        set_drop(s_hair[i], LISTEN_HAIR * t / 256);
    }
}

static void move_pop(int to, int ms, lv_anim_path_cb_t path, lv_anim_completed_cb_t done)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_big_mouth);
    lv_anim_set_exec_cb(&a, set_pop);
    lv_anim_set_values(&a, s_pop, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, path);
    lv_anim_set_completed_cb(&a, done);
    lv_anim_start(&a); /* replaces the one that runs */
}

/* The colours of the listening face on top of the usual ones. */
static void set_fade(void *unused, int32_t opa)
{
    set_opa(s_big_muzzle, opa);
    set_opa(s_glow_cheek[0], opa);
    set_opa(s_glow_cheek[1], opa);
}

static void end_fade(lv_anim_t *unused)
{
    lv_anim_delete(s_big_muzzle, set_fade);
    set_fade(NULL, LV_OPA_COVER);
    lv_obj_set_flag(s_big_muzzle, LV_OBJ_FLAG_HIDDEN, !s_big_shown);
    for (int i = 0; i < 2; i++) {
        lv_obj_set_flag(s_glow_cheek[i], LV_OBJ_FLAG_HIDDEN, !s_big_shown && s_state != PET_LOVE);
    }
}

/* Big eyes that look around, a round mouth and flickering arcs: the microphone is on. */
static void show_listening(void)
{
    end_fade(NULL);
    lv_obj_t *own[] = {s_big_brow[0], s_big_brow[1], s_big_muzzle, s_big_mouth, s_waves};
    for (int i = 0; i < 5; i++) {
        lv_obj_set_flag(own[i], LV_OBJ_FLAG_HIDDEN, !s_big_shown);
    }
    lv_obj_set_flag(s_muzzle, LV_OBJ_FLAG_HIDDEN, s_big_shown);
    lv_obj_set_flag(s_mouth, LV_OBJ_FLAG_HIDDEN, s_big_shown);
    lv_anim_delete(s_big_lid, shut_big_eyes);
    shut_big_eyes(NULL, 0);
    if (s_big_shown) {
        lv_anim_delete(s_nose, set_drop);
        lv_timer_reset(s_sniff); /* not while the nose slides */
        set_pop(NULL, s_pop);
        move_pop(256, POP_MS, lv_anim_path_overshoot, NULL);
        lv_timer_set_period(s_look, 700);
        lv_timer_reset(s_look);
        lv_timer_resume(s_look);
        repeat(s_waves, set_opa, LV_OPA_COVER, LV_OPA_30, 450, 450);
    }
}

static void show_mouth(int open)
{
    if (open != s_mouth_now) {
        s_mouth_now = open;
        lv_image_set_src(s_mouth, s_mouths[open]);
    }
}

/* The mouth of a yawn; 0 is the usual closed one. */
static void set_yawn(void *obj, int32_t size)
{
    lv_obj_set_flag(s_yawn, LV_OBJ_FLAG_HIDDEN, size == 0);
    lv_obj_set_flag(s_mouth, LV_OBJ_FLAG_HIDDEN, size != 0);
    if (size && lv_image_get_src(s_yawn) != s_yawns[size - 1]) {
        lv_image_set_src(s_yawn, s_yawns[size - 1]);
    }
    /* The whole face stretches a little. */
    for (int i = 0; i < 2; i++) {
        set_drop(s_brow[i], -3 * size);
        set_drop(s_lid[i], -size);
    }
}

static void show_yawn(bool on)
{
    lv_anim_delete(s_yawn, set_yawn);
    for (int i = 0; i < 2; i++) {
        set_drop(s_lid[i], 0);
    }
    lv_obj_add_flag(s_yawn, LV_OBJ_FLAG_HIDDEN);
    if (on) {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, s_yawn);
        lv_anim_set_exec_cb(&a, set_yawn);
        lv_anim_set_values(&a, 0, YAWNS);
        lv_anim_set_delay(&a, 100);
        lv_anim_set_duration(&a, 650);
        lv_anim_set_reverse_delay(&a, 600);
        lv_anim_set_reverse_duration(&a, 380);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
        lv_anim_start(&a);
    }
}

static void pip_set_mouth(int percent)
{
    percent = LV_CLAMP(0, percent, 100);
    int open = (percent * (MOUTHS - 1) + 50) / 100;
    show_mouth(open == 0 && s_state == PET_LOVE ? MOUTH_LOVE : open);
}

/* Drawing slows the recogniser down by a sixth, so hair and cheeks rest while Pip thinks. */
static void rest(bool on)
{
    lv_anim_t *a[HAIRS + 2];
    for (int i = 0; i < HAIRS; i++) {
        a[i] = lv_anim_get(s_hair[i], set_hair);
    }
    for (int i = 0; i < 2; i++) {
        a[HAIRS + i] = lv_anim_get(s_cheek[i], set_drop);
    }
    for (int i = 0; i < HAIRS + 2; i++) {
        if (a[i] && lv_anim_is_paused(a[i]) != on) {
            on ? lv_anim_pause(a[i]) : lv_anim_resume(a[i]);
        }
    }
}

/* The big eyes look straight at the child and the arcs stop flickering. */
static void pip_set_still(bool still)
{
    if (s_state != PET_LISTENING) {
        return;
    }
    rest(still);
    if (still) {
        lv_timer_pause(s_look);
        move_gaze((lv_point_t){0, 0}, 170);
        lv_anim_delete(s_waves, set_opa);
        set_opa(s_waves, LV_OPA_COVER);
    } else {
        lv_timer_resume(s_look);
        repeat(s_waves, set_opa, LV_OPA_COVER, LV_OPA_30, 450, 450);
    }
}

static void show_state(void)
{
    pet_state_t state = s_state;
    bool awake = state != PET_ASLEEP && state != PET_PEEKING, yawning = state == PET_YAWNING;
    bool wide = state == PET_SURPRISED;
    int open = wide ? EYE_WIDE : EYE_OPEN;
    for (int i = 0; i < 2; i++) {
        lv_obj_set_width(s_eye[i], wide ? EYE_WIDE_W : EYE_W);
        lv_image_set_src(lv_obj_get_child(s_eye[i], 0), s_lights[wide]);
        lv_image_set_src(s_brow[i], s_brows[wide ? BROW_SURPRISED : state == PET_LOVE ? BROW_LOVE : BROW_NORMAL][i]);
    }
    move_eye(0, state == PET_ASLEEP || yawning ? EYE_SHUT : open);
    move_eye(1, awake && !yawning ? open : EYE_SHUT);
    lv_obj_set_flag(s_brow[0], LV_OBJ_FLAG_HIDDEN, state == PET_ASLEEP || state == PET_LISTENING);
    lv_obj_set_flag(s_brow[1], LV_OBJ_FLAG_HIDDEN, !awake || state == PET_LISTENING);
    bool glowing = state == PET_LOVE || state == PET_LISTENING;
    for (int i = 0; i < 2; i++) {
        lv_obj_set_flag(s_glow_cheek[i], LV_OBJ_FLAG_HIDDEN, !glowing);
        lv_obj_set_flag(s_cheek[i], LV_OBJ_FLAG_HIDDEN, glowing);
    }
    glance(state == PET_THINKING);
    rest(state == PET_THINKING);
    show_love(state == PET_LOVE);
    show_listening();
    show_yawn(yawning);
    /* The white arcs of the listening face must stay the only sign there, and drawing slows
     * recognition down. */
    glass_show(state != PET_LISTENING && state != PET_THINKING, !awake);
    show_mouth(state == PET_SURPRISED ? MOUTH_O : state == PET_LOVE ? MOUTH_LOVE : 0);
}

/* The listening face has shrunk to the usual one: change over, and let its colours fade. */
static void end_listening(lv_anim_t *unused)
{
    s_big_shown = false;
    for (int i = 0; i < 2; i++) {
        lv_anim_delete(s_eye[i], set_eye);
        set_eye(s_eye[i], EYE_OPEN);
    }
    show_state();
    if (s_state == PET_LOVE) {
        return;
    }
    lv_obj_remove_flag(s_big_muzzle, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_glow_cheek[0], LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_glow_cheek[1], LV_OBJ_FLAG_HIDDEN);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_big_muzzle);
    lv_anim_set_exec_cb(&a, set_fade);
    lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_TRANSP);
    lv_anim_set_duration(&a, FADE_MS);
    lv_anim_set_completed_cb(&a, end_fade);
    lv_anim_start(&a);
}

static void pip_set_state(pet_state_t state)
{
    pet_state_t before = s_state;
    s_state = state;
    if (state == PET_LISTENING) {
        s_big_shown = true;
    } else if (s_big_shown) {
        if (before == PET_LISTENING) { /* shrink first, then show the new state */
            lv_timer_pause(s_look);
            lv_timer_reset(s_sniff);
            lv_anim_delete(s_nose, set_drop);
            lv_anim_delete(s_big_lid, shut_big_eyes);
            shut_big_eyes(NULL, 0);
            lv_anim_delete(s_waves, set_opa);
            set_opa(s_waves, LV_OPA_TRANSP); /* the microphone is off */
            move_gaze((lv_point_t){0, 0}, SHRINK_MS);
            move_pop(0, SHRINK_MS, lv_anim_path_ease_in_out, end_listening);
        }
        return;
    }
    show_state();
}

static void pip_create(lv_obj_t *parent)
{
    lv_obj_set_style_bg_color(parent, lv_color_hex(FUR), 0);
    glass_create(parent, FUR);
    for (int i = 0; i < HAIRS; i++) {
        for (int pose = 0; pose < HAIR_POSES; pose++) {
            layer_t *l = paint_hair(i, pose);
            s_hairs[i][pose] = &l->dsc;
            if (pose == HAIR_POSES / 2) {
                s_hair[i] = add_layer(parent, l, 0);
            }
        }
        /* Slightly different speeds, so that they drift in and out of step. */
        repeat(s_hair[i], set_hair, 0, HAIR_POSES - 1, 1300 + 170 * i, 1300 + 170 * i);
    }

    layer_t *light = paint_eye_light(false), *lid = paint_lid();
    s_lights[0] = &light->dsc;
    s_lights[1] = &paint_eye_light(true)->dsc;
    const float usual = s_scale, big = usual * LISTEN_ZOOM;
    s_scale = big;
    layer_t *big_eye = paint_big_eye(), *big_light = paint_big_light(), *big_lid = paint_big_lid();
    for (int i = 0; i < 2; i++) {
        s_big_eye[i] = add_layer(parent, big_eye, i * BIG_EYE_RIGHT);
        s_big_light[i] = add_layer(s_big_eye[i], big_light, 0);
        lv_obj_set_pos(s_big_light[i], lroundf(PX(big_light->x - big_eye->x)), lroundf(PX(big_light->y - big_eye->y)));
        lv_obj_add_flag(s_big_eye[i], LV_OBJ_FLAG_OVERFLOW_VISIBLE);
        /* Both grow from the middle of the eye. */
        int x = lroundf(PX(BIG_EYE_X - big_eye->x)), y = lroundf(PX(BIG_EYE_Y - big_eye->y));
        lv_image_set_pivot(s_big_eye[i], x, y);
        lv_image_set_pivot(s_big_light[i], x - lroundf(PX(big_light->x - big_eye->x)), y - lroundf(PX(big_light->y - big_eye->y)));
        s_big_lid[i] = add_layer(parent, big_lid, i * BIG_EYE_RIGHT);
    }
    s_scale = usual;
    for (int i = 0; i < 2; i++) {
        /* The hearts are partly behind the cheeks and the muzzle. */
        s_heart[i] = add_layer(parent, paint_heart_eye(i), 0);
        s_sparkles[i] = add_layer(parent, paint_sparkles(i), 0);
        s_cheek[i] = add_layer(parent, paint_cheek(i), 0);
        s_glow_cheek[i] = add_layer(parent, paint_glowing_cheek(i), 0);
        repeat(s_cheek[i], set_drop, -3, 3, 2100, 2100); /* slow breathing */
    }
    s_muzzle = add_layer(parent, paint_muzzle(), 0);
    s_scale = big;
    s_big_muzzle = add_layer(parent, paint_big_muzzle(), 0);
    s_big_mouth = add_layer(parent, paint_big_mouth(), 0);
    s_waves = add_layer(parent, paint_waves(), 0);
    for (int i = 0; i < 2; i++) {
        s_big_brow[i] = add_layer(parent, paint_big_brow(i), 0);
    }
    s_scale = usual;
    s_nose = add_layer(parent, paint_nose(), 0);

    for (int i = 0; i < 2; i++) {
        s_eye[i] = add_round(parent, EYE_W, EYE_SHUT, i == 0 ? -104 : 96, -31);
        lv_obj_set_style_bg_color(s_eye[i], lv_color_hex(DARK), 0);
        lv_obj_set_style_bg_opa(s_eye[i], LV_OPA_COVER, 0);
        lv_obj_t *img = add_layer(s_eye[i], light, 0);
        lv_obj_align(img, LV_ALIGN_CENTER, lroundf(PX(354 - 348)), lroundf(PX(548 - 544)));
        s_lid[i] = add_layer(parent, lid, i == 0 ? 0 : 551);
        layer_t *brow = paint_brow(i, BROW_NORMAL);
        s_brow[i] = add_layer(parent, brow, 0);
        s_brows[BROW_NORMAL][i] = &brow->dsc;
        for (int kind = BROW_NORMAL + 1; kind < BROWS; kind++) {
            s_brows[kind][i] = &paint_brow(i, kind)->dsc;
        }
    }

    for (int i = 0; i < MOUTHS; i++) {
        s_mouths[i] = &paint_mouth(i)->dsc;
    }
    s_mouths[MOUTH_O] = &paint_round_mouth()->dsc;
    s_mouths[MOUTH_LOVE] = &paint_tongue_mouth()->dsc;
    s_mouth = lv_image_create(parent);
    lv_image_set_src(s_mouth, s_mouths[0]);
    lv_obj_set_pos(s_mouth, lroundf(AT(525)), lroundf(AT(MOUTH_TOP)));
    lv_obj_remove_flag(s_mouth, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    layer_t *yawn = NULL;
    for (int i = 0; i < YAWNS; i++) {
        yawn = paint_yawn(i);
        s_yawns[i] = &yawn->dsc;
    }
    s_yawn = add_layer(parent, yawn, 0);

    /* Smoothing while they grow and shrink would cost pictures per second. */
    lv_obj_t *growing[] = {s_big_eye[0], s_big_eye[1], s_big_light[0], s_big_light[1],
                           s_big_brow[0], s_big_brow[1], s_big_mouth, s_waves};
    for (int i = 0; i < 8; i++) {
        lv_image_set_antialias(growing[i], false);
    }

    s_look = lv_timer_create(look, 700, NULL);
    lv_timer_pause(s_look);
    set_pop(NULL, 0);
    lv_timer_create(blink, 3000, NULL);
    s_sniff = lv_timer_create(sniff, 2500, NULL);
    pip_set_state(PET_ASLEEP);
}

const pet_t pet_pip = {
    .name = "River",
    .create = pip_create,
    .set_state = pip_set_state,
    .set_mouth = pip_set_mouth,
    .set_still = pip_set_still,
    .set_battery = glass_set_battery,
};
