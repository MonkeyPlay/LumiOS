/* Domed glass over a face, see glass.h. The glass itself is one fixed picture behind the face,
 * at the rim only: nothing moves there, so it is hardly ever drawn again. */
#include "glass.h"

#include <math.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#include "esp_heap_caps.h"
#define IMAGE_ALLOC(n) heap_caps_malloc(n, MALLOC_CAP_SPIRAM)
#else
#define EXT_RAM_BSS_ATTR
#define IMAGE_ALLOC(n) lv_malloc(n) /* preview on a computer */
#endif

#define SCREEN   466
#define R        (SCREEN / 2.0f)
#define TILE     26
#define INNER    0.80f    /* the glass begins here; 1 is the edge of the screen */
#define PANES    6
#define OUT      0.94f    /* outer edge of the panes */
#define CORNER   4.0f     /* pixels */
#define MARGIN   14       /* room for the glow around a pane */
#define GLOW     5        /* its reach, pixels */
#define FULL     145      /* opacity of a full pane, of 255: brighter looked too strong on the screen */
#define FULL_LOW 215      /* the red one has to be noticed */
#define EMPTY    13       /* opacity of a used-up pane, of 255 */
#define LIGHT    0xFFEEE6 /* mixing in few shades adds a little green */
#define LOW      0xEC5430
#define FADE_MS  200
#define STEP_MS  600

/* A window as it was measured in the user's picture: degrees from the top, and the inner edge
 * at both ends. */
static const struct { float from, to, in_from, in_to; } s_shape[PANES] = {
    {-65.9f, -54.8f, 0.805f, 0.815f}, {-52.7f, -36.0f, 0.823f, 0.840f}, {-34.5f, -19.0f, 0.840f, 0.835f},
    {-17.0f, 6.7f, 0.837f, 0.846f},   {8.7f, 15.2f, 0.843f, 0.850f},    {17.5f, 43.2f, 0.855f, 0.912f},
};

static lv_obj_t *s_pane[PANES];
static int s_percent = -1, s_step, s_shine; /* s_shine: 0 hidden to 255 */
static bool s_charging, s_low, s_shown, s_moving;

static float smooth(float from, float to, float x)
{
    float t = LV_CLAMP(0.0f, (x - from) / (to - from), 1.0f);
    return t * t * (3 - 2 * t);
}

static void toward(float c[3], uint32_t color, float a)
{
    for (int i = 0; i < 3; i++) {
        c[i] += (((color >> (16 - 8 * i)) & 0xFF) - c[i]) * a;
    }
}

/* ---- The glass ---- */

/* What depends only on the distance from the middle, prepared because it is slow. */
#define STEPS 512
typedef struct { float shade, rim, back; } ring_t;

static uint16_t glass_pixel(const ring_t *rings, uint32_t fur, int px, int py)
{
    static const uint8_t pattern[8][8] = {
        {0, 32, 8, 40, 2, 34, 10, 42}, {48, 16, 56, 24, 50, 18, 58, 26}, {12, 44, 4, 36, 14, 46, 6, 38}, {60, 28, 52, 20, 62, 30, 54, 22},
        {3, 35, 11, 43, 1, 33, 9, 41}, {51, 19, 59, 27, 49, 17, 57, 25}, {15, 47, 7, 39, 13, 45, 5, 37}, {63, 31, 55, 23, 61, 29, 53, 21}};
    float c[3] = {fur >> 16 & 0xFF, fur >> 8 & 0xFF, fur & 0xFF};
    const float plain[3] = {c[0], c[1], c[2]};
    float x = (px + 0.5f - R) / R, y = (R - py - 0.5f) / R, r = sqrtf(x * x + y * y);
    if (r > INNER) {
        const ring_t *ring = &rings[LV_MIN(STEPS - 1, (int)((r - INNER) / (1 - INNER) * STEPS))];
        /* 1 towards the window, at the upper left, and towards the light it throws opposite */
        float window = (-0.515f * x + 0.857f * y) / r, across = (0.616f * x - 0.788f * y) / r;
        float w2 = LV_MAX(window, 0) * LV_MAX(window, 0), a2 = LV_MAX(across, 0) * LV_MAX(across, 0), a8 = a2 * a2 * a2 * a2;
        toward(c, 0x964816, ring->shade * (0.55f + 0.45f * smooth(0.117f, 0.933f, (1 - window) / 2)));
        toward(c, 0xFFECCD, ring->back * a8 * a2 * a2);           /* reflected by the back of the glass */
        toward(c, 0xFFF6E8, ring->rim * (0.55f * w2 * w2 + 0.30f * a8)); /* the edge catches light */
    }
    /* The screen has few shades: a fine pattern hides the steps. Plain fur gets none, so that
     * the picture's edge cannot be seen. */
    static const int most[3] = {31, 63, 31}, drop[3] = {3, 2, 3};
    float t = (pattern[py & 7][px & 7] + 0.5f) / 64;
    int v[3];
    for (int i = 0; i < 3; i++) {
        v[i] = (int)floorf(((int)plain[i] >> drop[i]) + (c[i] - plain[i]) * most[i] / 255 + t);
        v[i] = LV_CLAMP(0, v[i], most[i]);
    }
    return v[0] << 11 | v[1] << 5 | v[2];
}

static bool needs_glass(int column, int row)
{
    /* The farthest corner reaches the rim, and the nearest point is on the screen. */
    float x0 = column * TILE - R, y0 = row * TILE - R, x1 = x0 + TILE, y1 = y0 + TILE;
    float fx = LV_MAX(fabsf(x0), fabsf(x1)), fy = LV_MAX(fabsf(y0), fabsf(y1));
    float nx = x0 > 0 ? x0 : x1 < 0 ? x1 : 0, ny = y0 > 0 ? y0 : y1 < 0 ? y1 : 0;
    return fx * fx + fy * fy > 0.86f * 0.86f * R * R && nx * nx + ny * ny < R * R;
}

static void describe(lv_image_dsc_t *d, uint8_t *data, lv_color_format_t format, int w, int h)
{
    int bytes = format == LV_COLOR_FORMAT_A8 ? 1 : 2;
    memset(d, 0, sizeof(*d));
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = format;
    d->header.w = w;
    d->header.h = h;
    d->header.stride = w * bytes;
    d->data_size = (uint32_t)w * h * bytes;
    d->data = data;
}

/* The rim is drawn by the parent itself: an object for each strip would take 6 KB of internal
 * RAM, and the screen then has too little while Pip listens. */
#define TILES  ((SCREEN + TILE - 1) / TILE)
#define STRIPS (2 * TILES)
static EXT_RAM_BSS_ATTR struct { lv_image_dsc_t image; int16_t x, y; } s_strip[STRIPS];
static int s_strips;

static void draw_rim(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t parent;
    lv_obj_get_coords(lv_event_get_target_obj(e), &parent);
    lv_draw_image_dsc_t draw;
    lv_draw_image_dsc_init(&draw);
    for (int i = 0; i < s_strips; i++) {
        lv_area_t area = {.x1 = parent.x1 + s_strip[i].x, .y1 = parent.y1 + s_strip[i].y};
        area.x2 = area.x1 + s_strip[i].image.header.w - 1;
        area.y2 = area.y1 + s_strip[i].image.header.h - 1;
        const lv_area_t *seen = &layer->_clip_area; /* the part being drawn again */
        if (area.x1 <= seen->x2 && area.x2 >= seen->x1 && area.y1 <= seen->y2 && area.y2 >= seen->y1) {
            draw.src = &s_strip[i].image;
            lv_draw_image(layer, &draw, &area);
        }
    }
}

static void create_rim(lv_obj_t *parent, uint32_t fur)
{
    ring_t *rings = lv_malloc(STEPS * sizeof(*rings));
    LV_ASSERT_MALLOC(rings);
    for (int i = 0; i < STEPS; i++) {
        float r = INNER + (1 - INNER) * (i + 0.5f) / STEPS, e = (r - 0.982f) / 0.007f;
        rings[i] = (ring_t){0.30f * smooth(0.86f, 1, r), expf(-e * e), 0.34f * smooth(INNER, 0.93f, r) * (1 - smooth(0.935f, 0.955f, r))};
    }
    for (int row = 0; row < TILES; row++) {
        for (int from = 0, to; from < TILES; from = to + 1) {
            for (to = from; to < TILES && needs_glass(to, row); to++) {
            }
            if (to == from) {
                continue;
            }
            int x = from * TILE, y = row * TILE, w = LV_MIN(to * TILE, SCREEN) - x, h = LV_MIN(y + TILE, SCREEN) - y;
            uint16_t *data = IMAGE_ALLOC((size_t)w * h * 2);
            LV_ASSERT_MALLOC(data);
            for (int i = 0; i < w * h; i++) {
                data[i] = glass_pixel(rings, fur, x + i % w, y + i / w);
            }
            LV_ASSERT(s_strips < STRIPS);
            describe(&s_strip[s_strips].image, (uint8_t *)data, LV_COLOR_FORMAT_RGB565, w, h);
            s_strip[s_strips].x = x;
            s_strip[s_strips++].y = y;
        }
    }
    lv_free(rings);
    lv_obj_add_event_cb(parent, draw_rim, LV_EVENT_DRAW_MAIN_END, NULL);
}

/* ---- The panes ---- */

/* Average over 2 * GLOW + 1 pixels along lines `step` apart. */
static void blur(const uint8_t *in, uint8_t *out, int count, int step, int lines, int next)
{
    for (int l = 0; l < lines; l++) {
        int sum = 0;
        for (int i = -GLOW; i < count; i++) {
            sum += i + GLOW < count ? in[l * next + (i + GLOW) * step] : 0;
            sum -= i - GLOW - 1 >= 0 ? in[l * next + (i - GLOW - 1) * step] : 0;
            if (i >= 0) {
                out[l * next + i * step] = sum / (2 * GLOW + 1);
            }
        }
    }
}

static lv_obj_t *create_pane(lv_obj_t *parent, int n)
{
    const float rad = 3.14159265f / 180, a = s_shape[n].from, b = s_shape[n].to;
    float x0 = SCREEN, y0 = SCREEN, x1 = 0, y1 = 0;
    for (int i = 0; i <= 40; i++) {
        float d = (a + (b - a) * (i / 2) / 20) * rad, r = i & 1 ? OUT : s_shape[n].in_from;
        x0 = LV_MIN(x0, R + r * R * sinf(d)), x1 = LV_MAX(x1, R + r * R * sinf(d));
        y0 = LV_MIN(y0, R - r * R * cosf(d)), y1 = LV_MAX(y1, R - r * R * cosf(d));
    }
    int x = LV_MAX(0, (int)x0 - MARGIN), y = LV_MAX(0, (int)y0 - MARGIN);
    int w = LV_MIN(SCREEN, (int)x1 + MARGIN) - x, h = LV_MIN(SCREEN, (int)y1 + MARGIN) - y;
    size_t size = (size_t)w * h;
    uint8_t *data = IMAGE_ALLOC(size), *glow = IMAGE_ALLOC(size), *spare = IMAGE_ALLOC(size);
    LV_ASSERT_MALLOC(data && glow && spare);
    memset(data, 0, size);
    for (size_t i = 0; i < size; i++) {
        float dx = x + (int)(i % w) + 0.5f - R, dy = R - (y + (int)(i / w)) - 0.5f, r = sqrtf(dx * dx + dy * dy);
        if (r < 0.79f * R || r > 0.96f * R) {
            continue;
        }
        float d = atan2f(dx, dy) / rad, along = LV_CLAMP(0.0f, (d - a) / (b - a), 1.0f);
        float inner = (s_shape[n].in_from + (s_shape[n].in_to - s_shape[n].in_from) * along) * R, outer = OUT * R;
        /* Distance to a box with round corners, bent along the rim. */
        float high = (outer - inner) / 2, corner = LV_MIN(CORNER, high);
        float u = fabsf(d - (a + b) / 2) * rad * r - ((b - a) / 2 * rad * r - corner), v = fabsf(r - (outer + inner) / 2) - (high - corner);
        float out = hypotf(LV_MAX(u, 0), LV_MAX(v, 0)) + LV_MIN(LV_MAX(u, v), 0) - corner;
        float edge = 1 - smooth(-1.3f, 1.3f, out);
        if (edge > 0) {
            /* Brightest at the rim and at the upper left, as a window is never even. */
            float deep = LV_CLAMP(0.0f, (r - inner) / (outer - inner), 1.0f), side = (d + 32) / 30;
            data[i] = 255 * edge * (0.42f + 0.58f * deep) * LV_MIN(1.0f, 0.80f + 0.20f * expf(-side * side) - 0.28f * smooth(8, 43, d));
        }
    }
    blur(data, spare, w, 1, h, w);
    blur(spare, glow, h, w, w, 1);
    blur(glow, spare, w, 1, h, w);
    blur(spare, glow, h, w, w, 1);
    for (size_t i = 0; i < size; i++) {
        data[i] = LV_MIN(255, data[i] + glow[i] * 3 / 10);
    }
#ifdef ESP_PLATFORM
    heap_caps_free(glow);
    heap_caps_free(spare);
#else
    lv_free(glow);
    lv_free(spare);
#endif
    static EXT_RAM_BSS_ATTR lv_image_dsc_t image[PANES];
    describe(&image[n], data, LV_COLOR_FORMAT_A8, w, h);
    lv_obj_t *pane = lv_image_create(parent);
    lv_image_set_src(pane, &image[n]);
    lv_obj_set_pos(pane, x, y);
    lv_obj_remove_flag(pane, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_image_recolor(pane, lv_color_hex(LIGHT), 0);
    lv_obj_set_style_image_recolor_opa(pane, LV_OPA_COVER, 0);
    lv_obj_add_flag(pane, LV_OBJ_FLAG_HIDDEN);
    return pane;
}

/* Panes that are full. Never none, as that would look like no battery. */
static int full_panes(void)
{
    return s_low ? 1 : LV_CLAMP(1, (s_percent * PANES + 50) / 100, PANES);
}

static void show_panes(void)
{
    int full = full_panes();
    if (s_charging && s_moving) { /* from what is there to the thin end, and again */
        int from = LV_MIN(full, PANES - 1);
        full = from + s_step % (PANES - from + 1);
    }
    for (int i = 0; i < PANES; i++) {
        int opa = (i < full ? s_low ? FULL_LOW : FULL : EMPTY) * s_shine / 255;
        /* Setting the same value would draw it again. */
        if (opa != lv_obj_get_style_image_opa(s_pane[i], 0)) {
            lv_obj_set_style_image_opa(s_pane[i], opa, 0);
        }
        if (lv_obj_has_flag(s_pane[i], LV_OBJ_FLAG_HIDDEN) != !opa) {
            lv_obj_set_flag(s_pane[i], LV_OBJ_FLAG_HIDDEN, !opa);
        }
    }
    lv_color_t color = lv_color_hex(s_low ? LOW : LIGHT);
    if (!lv_color_eq(color, lv_obj_get_style_image_recolor(s_pane[0], 0))) {
        lv_obj_set_style_image_recolor(s_pane[0], color, 0);
    }
}

static void set_shine(void *unused, int32_t shine)
{
    s_shine = shine;
    show_panes();
}

static void update(void)
{
    static int goal;
    int want = s_shown && s_percent >= 0 ? 255 : 0;
    if (want != goal) {
        goal = want;
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, &s_shine);
        lv_anim_set_exec_cb(&a, set_shine);
        lv_anim_set_values(&a, s_shine, want);
        lv_anim_set_duration(&a, FADE_MS);
        lv_anim_start(&a);
    }
    show_panes();
}

static void step(lv_timer_t *t)
{
    if (s_charging && s_moving && s_shine) {
        s_step++;
        show_panes();
    }
}

void glass_create(lv_obj_t *parent, uint32_t fur)
{
    create_rim(parent, fur);
    for (int i = 0; i < PANES; i++) {
        s_pane[i] = create_pane(parent, i);
    }
    lv_timer_create(step, STEP_MS, NULL);
}

void glass_set_battery(int percent, bool charging, bool low)
{
    if (percent != s_percent || charging != s_charging || low != s_low) {
        if (charging != s_charging) {
            s_step = 0;
        }
        s_percent = percent;
        s_charging = charging;
        s_low = low;
        update();
    }
}

void glass_show(bool panes, bool moving)
{
    if (panes != s_shown || moving != s_moving) {
        s_shown = panes;
        s_moving = moving;
        s_step = 0;
        update();
    }
}
