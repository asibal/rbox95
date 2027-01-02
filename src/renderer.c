/* The Resona Box factory UI renderer, moved from the firmware into the factory app (GPL-3.0). */
#include "ui_pixel_font.h"
#include "renderer.h"

#include <stddef.h>
#include <resona/libc.h>

#define UI_BG        0x07090CU
#define UI_INK       0xE8E3D3U
#define UI_MUTED     0x746F67U
#define UI_LABEL     0xB4AEA2U
#define UI_GRID      0x403E3AU
#define UI_CYAN      0x27CED4U
#define UI_CYAN_DIM  0x123B3FU
#define UI_GREEN     0x42C978U
#define UI_YELLOW    0xE0BE3BU
#define UI_RED       0xDA3644U
#define UI_PANEL     0x111720U

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

static uint16_t rgb565(uint32_t rgb)
{
    uint8_t r = (uint8_t)(rgb >> 16);
    uint8_t g = (uint8_t)(rgb >> 8);
    uint8_t b = (uint8_t)rgb;

    return (uint16_t)(((uint16_t)(r >> 3) << 11) |
                      ((uint16_t)(g >> 2) << 5) |
                      (uint16_t)(b >> 3));
}

static void fill565(uint16_t *fb, int x, int y, int w, int h,
                    uint16_t pixel)
{
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > (int)BOX_UI_WIDTH ? (int)BOX_UI_WIDTH : x + w;
    int y1 = y + h > (int)BOX_UI_HEIGHT ? (int)BOX_UI_HEIGHT : y + h;
    int xx;
    int yy;

    if (!fb || w <= 0 || h <= 0 || x0 >= x1 || y0 >= y1) {
        return;
    }
    for (yy = y0; yy < y1; ++yy) {
        uint16_t *row = fb + (size_t)yy * BOX_UI_WIDTH;
        for (xx = x0; xx < x1; ++xx) {
            row[xx] = pixel;
        }
    }
}

static void fill(uint16_t *fb, int x, int y, int w, int h, uint32_t rgb)
{
    fill565(fb, x, y, w, h, rgb565(rgb));
}

static void fill_rounded_rect(uint16_t *fb, int x, int y, int w, int h,
                              int radius, uint16_t pixel)
{
    int r = radius;
    int row;

    if (r < 0) r = 0;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    for (row = 0; row < h; ++row) {
        int inset = 0;

        if (row < r || row >= h - r) {
            int ro = row < r ? row : h - 1 - row;
            int dy2 = 2 * (r - ro - 1);

            for (inset = 0; inset < r; ++inset) {
                int dx2 = 2 * (r - inset - 1);

                if (dx2 * dx2 + dy2 * dy2 <= 4 * r * r) break;
            }
        }
        fill565(fb, x + inset, y + row, w - 2 * inset, 1, pixel);
    }
}

static uint16_t dim_rgb565(uint16_t pixel)
{
    uint16_t bg = rgb565(UI_BG);
    unsigned r = (pixel >> 11) & 0x1FU;
    unsigned g = (pixel >> 5) & 0x3FU;
    unsigned b = pixel & 0x1FU;
    unsigned bg_r = (bg >> 11) & 0x1FU;
    unsigned bg_g = (bg >> 5) & 0x3FU;
    unsigned bg_b = bg & 0x1FU;

    r = (r * 2U + bg_r * 3U) / 5U;
    g = (g * 2U + bg_g * 3U) / 5U;
    b = (b * 2U + bg_b * 3U) / 5U;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static int text_width(const char *value, int scale, int spacing);
static void text(uint16_t *fb, int x, int y, const char *value,
                 uint32_t rgb, int scale, int spacing);
static void text_center(uint16_t *fb, int center, int y, const char *value,
                        uint32_t rgb, int scale, int spacing);

/* Every effect tile is a coloured rectangle the size of the old pedal artwork,
 * with the effect name in white. */
static const char *factory_tile_name(uint8_t role)
{
    static const char *const names[BOX_UI_ROLE_COUNT] = {
        "GATE", "COMP", "RESONA", "NAM", "CAB"
    };

    return role < BOX_UI_ROLE_COUNT ? names[role] : "EFFECT";
}

static uint32_t factory_tile_color(uint8_t role)
{
    switch (role) {
    case 0: /* Gate */
    case 1: /* Compressor */
        return 0x8B8B8BU;
    case 2: /* Resona */
    case 3: /* NAM */
        return 0xFF003CU;
    case 4: /* Cab */
        return 0xFF8A00U;
    default:
        return 0x333333U;
    }
}

static bool name_equals(const char *a, const char *b)
{
    if (!a || !b) {
        return false;
    }
    for (;;) {
        char ca = *a++;
        char cb = *b++;

        if (ca >= 'a' && ca <= 'z') ca = (char)(ca - ('a' - 'A'));
        if (cb >= 'a' && cb <= 'z') cb = (char)(cb - ('a' - 'A'));
        if (ca != cb) return false;
        if (!ca) return true;
    }
}

static uint32_t pack_tile_color(const char *name)
{
    if (name_equals(name, "Micro Delay") ||
        name_equals(name, "Micro Reverb") ||
        name_equals(name, "Micro Room")) {
        return 0x88C100U;
    }
    if (name_equals(name, "Micro Tremolo") ||
        name_equals(name, "Micro Chorus") ||
        name_equals(name, "Micro Flanger") ||
        name_equals(name, "Micro Centaur")) {
        return 0x0098A3U;
    }
    if (name_equals(name, "Micro Gain") ||
        name_equals(name, "Micro EQ")) {
        return 0x8B8B8BU;
    }
    return 0x3105D2U;
}

static const char *tile_display_name(const char *name)
{
    static const struct {
        const char *name;
        const char *shown;
    } map[] = {
        { "gate", "gate" },
        { "comp", "comp" },
        { "resona", "rsn" },
        { "nam", "nam" },
        { "cab", "cab" },
        { "micro chorus", "cho" },
        { "micro delay", "dly" },
        { "micro reverb", "rvb" },
        { "micro room", "room" },
        { "micro eq", "eq" },
        { "micro gain", "gain" },
        { "micro flanger", "flng" },
        { "micro tremolo", "trem" },
    };
    size_t i;

    if (!name) {
        return "RPK";
    }
    for (i = 0U; i < sizeof(map) / sizeof(map[0]); ++i) {
        if (name_equals(name, map[i].name)) {
            return map[i].shown;
        }
    }
    return name;
}

static uint32_t dim_rgb24(uint32_t rgb)
{
    uint16_t d = dim_rgb565(rgb565(rgb));

    return ((uint32_t)(((d >> 11) & 0x1FU) << 3) << 16) |
           ((uint32_t)(((d >> 5) & 0x3FU) << 2) << 8) |
           (uint32_t)((d & 0x1FU) << 3);
}

static void draw_effect_tile(uint16_t *fb, int x, int y, int w,
                             const char *name, uint32_t color,
                             bool enabled, bool parallel)
{
    const char *next = tile_display_name(name);
    uint16_t pixel = rgb565(color);
    uint32_t text_rgb = enabled ? 0xFFFFFFU : dim_rgb24(0xFFFFFFU);
    const int scale = 3;
    const int spacing = 1;
    const int avail_w = w - 5; /* 3 px left and 2 px right inset */
    size_t max_chars = (size_t)((avail_w + 1) / (5 * scale + spacing));
    char shown[9];
    size_t n = 0U;

    fill_rounded_rect(fb, x, y + 1, w, 37, 6,
                      enabled ? pixel : dim_rgb565(pixel));
    if (parallel) {
        /* White markers above and below the name, symmetric in the tile. */
        fill(fb, x + 8, y + 3, w - 16, 2, text_rgb);
        fill(fb, x + 8, y + 34, w - 16, 2, text_rgb);
    }
    /* Single vertically centred line at scale 3; whatever fits the tile is
     * shown, the rest is truncated. */
    while (next[n] && n < max_chars && n < sizeof(shown) - 1U) {
        shown[n] = next[n];
        ++n;
    }
    shown[n] = '\0';
    text(fb, x + 3, y + 9, shown, text_rgb, scale, spacing);
}

static void draw_effect_art(uint16_t *fb, uint8_t role, int x, int y, int w,
                            bool selected, bool enabled, const char *pack,
                            bool parallel)
{
    if (pack) {
        draw_effect_tile(fb, x, y, w, pack, pack_tile_color(pack), enabled, parallel);
    } else {
        draw_effect_tile(fb, x, y, w, factory_tile_name(role),
                         factory_tile_color(role), enabled, parallel);
    }
    if (selected) {
        fill(fb, x + (w - 42) / 2, y + 43, 42, 2, UI_CYAN);
    }
}

static void dotted_rule_color(uint16_t *fb, int y, uint32_t color)
{
    int x;

    for (x = 8; x < 312; x += 3) {
        fill(fb, x, y, 1, 1, color);
    }
}

static void dotted_rule(uint16_t *fb, int y)
{
    dotted_rule_color(fb, y, UI_GRID);
}

static int text_width(const char *text, int scale, int spacing)
{
    size_t len = text ? strlen(text) : 0U;

    return len == 0U ? 0 : (int)len * (5 * scale + spacing) - spacing;
}

static void text(uint16_t *fb, int x, int y, const char *value,
                 uint32_t rgb, int scale, int spacing)
{
    const char *p = value;

    if (!value || scale <= 0) {
        return;
    }
    while (*p) {
        const uint8_t *rows = ui_pixel_glyph_rows(*p++);
        int gy;
        int gx;

        for (gy = 0; gy < 7; ++gy) {
            for (gx = 0; gx < 5; ++gx) {
                if ((rows[gy] & (uint8_t)(1U << (4 - gx))) != 0U) {
                    fill(fb, x + gx * scale, y + gy * scale,
                         scale, scale, rgb);
                }
            }
        }
        x += 5 * scale + spacing;
    }
}

static void text_right(uint16_t *fb, int right, int y, const char *value,
                       uint32_t rgb, int scale, int spacing)
{
    text(fb, right - text_width(value, scale, spacing), y,
         value, rgb, scale, spacing);
}

static void text_center(uint16_t *fb, int center, int y, const char *value,
                        uint32_t rgb, int scale, int spacing)
{
    text(fb, center - text_width(value, scale, spacing) / 2, y,
         value, rgb, scale, spacing);
}

static void format_counter(char out[12], uint8_t index, uint8_t count)
{
    unsigned shown = count == 0U ? 0U : (unsigned)index + 1U;

    snprintf(out, 12U, "%02u / %02u", shown, (unsigned)count);
}

static void format_compact_counter(char out[8], uint8_t index, uint8_t count)
{
    unsigned shown = (unsigned)index + 1U;

    if (count == 0U || index >= count) {
        out[0] = '\0';
        return;
    }
    snprintf(out, 8U, "%02u/%02u", shown, (unsigned)count);
}

static void format_preset_index(char out[4], uint8_t index, bool valid)
{
    unsigned shown;

    if (!valid || index >= BOX_PRESET_COUNT) {
        out[0] = '\0';
        return;
    }
    shown = (unsigned)index + 1U;
    if (shown >= 10U) {
        out[0] = (char)('0' + (shown / 10U) % 10U);
        out[1] = (char)('0' + shown % 10U);
        out[2] = '\0';
    } else {
        out[0] = (char)('0' + shown);
        out[1] = '\0';
    }
}

static void format_volume(char out[4], uint8_t volume)
{
    /* The display clamps at 99 (the header readout is sized for 2
     * characters); the actual volume setting is untouched. */
    unsigned value = volume > 99U ? 99U : volume;

    out[0] = value >= 10U ? (char)('0' + value / 10U) : ' ';
    out[1] = (char)('0' + value % 10U);
    out[2] = '\0';
}

static void meter(uint16_t *fb, int x, int y, uint8_t level)
{
    /* P->meters reports 0..9; spread that across the 10 segments. */
    unsigned clamped = level > 9U ? 9U : level;
    unsigned lit = (clamped * 10U + 4U) / 9U;
    unsigned i;

    for (i = 0U; i < 10U; ++i) {
        uint32_t color = UI_GRID;

        if (i < lit) {
            color = i < 6U ? UI_GREEN : (i < 9U ? UI_YELLOW : UI_RED);
        }
        fill(fb, x + (int)i * 11, y, 8, 8, color);
    }
}

void box_ui_render_meters(uint16_t *framebuffer,
                              uint8_t input_level,
                              uint8_t output_level)
{
    if (!framebuffer) {
        return;
    }

    /* These are the only changing pixels on the performance page. Keeping
     * both meters in one shallow top-row strip prevents a full-frame flush. */
    fill(framebuffer, 38, 0, 110, 11, UI_BG);
    fill(framebuffer, 198, 0, 110, 11, UI_BG);
    meter(framebuffer, 38, 0, input_level);
    meter(framebuffer, 198, 0, output_level);
}

void box_ui_render_meter_header(uint16_t *fb,
                                    uint8_t input_level,
                                    uint8_t output_level)
{
    if (!fb) return;
    text_center(fb, 22, 1, "IN", UI_INK, 1, 1);
    text_center(fb, 182, 1, "OUT", UI_INK, 1, 1);
    box_ui_render_meters(fb, input_level, output_level);
}

static void draw_settings_icon(uint16_t *fb, int x, int y)
{
    uint32_t color = UI_MUTED;

    fill(fb, x, y + 2, 18, 1, color);
    fill(fb, x + 4, y, 3, 5, color);
    fill(fb, x, y + 9, 18, 1, color);
    fill(fb, x + 11, y + 7, 3, 5, color);
    fill(fb, x, y + 16, 18, 1, color);
    fill(fb, x + 7, y + 14, 3, 5, color);
}

static void draw_pixel_check(uint16_t *fb, int x, int y, uint32_t color)
{
    fill(fb, x, y + 4, 3, 3, color);
    fill(fb, x + 3, y + 7, 3, 3, color);
    fill(fb, x + 6, y + 4, 3, 3, color);
    fill(fb, x + 9, y + 1, 3, 3, color);
}

static void draw_popup_panel(uint16_t *fb, uint32_t bar)
{
    fill(fb, 8, 68, 304, 92, UI_CYAN_DIM);
    fill(fb, 8, 68, 3, 92, bar);
    dotted_rule(fb, 67);
    dotted_rule(fb, 160);
}

static void draw_saved_overlay(uint16_t *fb)
{
    draw_popup_panel(fb, UI_YELLOW);
    text(fb, 20, 82, "PRESET", UI_MUTED, 2, 1);
    text(fb, 20, 112, "SAVED", UI_YELLOW, 3, 2);
    draw_pixel_check(fb, 278, 116, UI_GREEN);
}

void box_ui_render_saved_overlay(uint16_t *framebuffer)
{
    if (framebuffer) {
        draw_saved_overlay(framebuffer);
    }
}

static void draw_volume_overlay(uint16_t *fb, uint8_t volume)
{
    char value[4];
    unsigned lit = ((unsigned)volume * 10U + 50U) / 100U;
    unsigned i;

    format_volume(value, volume);
    draw_popup_panel(fb, UI_YELLOW);
    text(fb, 20, 80, "VOLUME", UI_MUTED, 2, 1);
    text_right(fb, 302, 80, value, UI_YELLOW, 3, 2);
    for (i = 0U; i < 10U; ++i) {
        uint32_t color = UI_GRID;

        if (i < lit) {
            color = i < 6U ? UI_GREEN : (i < 9U ? UI_YELLOW : UI_RED);
        }
        fill(fb, 20 + (int)i * 28, 130, 24, 8, color);
    }
}

static void draw_bypass_overlay(uint16_t *fb)
{
    draw_popup_panel(fb, UI_RED);
    text(fb, 20, 80, "EFFECTS", UI_MUTED, 2, 1);
    text(fb, 20, 112, "BYPASS", UI_RED, 3, 2);
}

static void draw_param_overlay(uint16_t *fb, const char *title,
                               const char *value)
{
    int title_scale = 2;

    draw_popup_panel(fb, UI_RED);
    if (text_width(title, 2, 1) > 270) {
        title_scale = 1;
    }
    text(fb, 20, title_scale == 2 ? 82 : 86, title ? title : "",
         UI_INK, title_scale, 1);
    text_right(fb, 302, 118, value ? value : "", UI_YELLOW, 3, 2);
}

/* Header row (y=18, h=27): preset | S box | volume | settings.
 * The preset box keeps its full number + name; the S box is the next
 * selectable item and follows the preset box's highlight/browsing colours.
 * SAVE is not in the header: it sits at the bottom left, last in cursor order. */
#define HEADER_Y          18
#define HEADER_H          27
#define HEADER_PRESET_X   0
#define HEADER_PRESET_W   183
#define HEADER_VOLUME_X   272
#define HEADER_VOLUME_W   40
#define HEADER_SETTINGS_X 239
#define HEADER_SETTINGS_W 30

static void draw_scene_box(uint16_t *fb, uint8_t scene_index,
                           bool selected, bool browse, uint8_t present_mask)
{
    char label[3];
    int cx = (int)BOX_UI_SCENE_BOX_X + (int)BOX_UI_SCENE_BOX_W / 2;
    uint32_t fg = browse ? UI_YELLOW : (selected ? UI_CYAN : UI_INK);

    if (scene_index >= BOX_UI_SCENE_COUNT) {
        scene_index = 0U;
    }
    fill(fb, (int)BOX_UI_SCENE_BOX_X, (int)BOX_UI_SCENE_BOX_Y,
         (int)BOX_UI_SCENE_BOX_W, (int)BOX_UI_SCENE_BOX_H,
         selected ? UI_CYAN_DIM : UI_PANEL);
    fill(fb, (int)BOX_UI_SCENE_BOX_X, (int)BOX_UI_SCENE_BOX_Y,
         (int)BOX_UI_SCENE_BOX_W, 1, UI_GRID);
    fill(fb, (int)BOX_UI_SCENE_BOX_X,
         (int)BOX_UI_SCENE_BOX_Y + (int)BOX_UI_SCENE_BOX_H - 1,
         (int)BOX_UI_SCENE_BOX_W, 1, UI_GRID);
    fill(fb, (int)BOX_UI_SCENE_BOX_X, (int)BOX_UI_SCENE_BOX_Y,
         1, (int)BOX_UI_SCENE_BOX_H, UI_GRID);
    fill(fb, (int)BOX_UI_SCENE_BOX_X + (int)BOX_UI_SCENE_BOX_W - 1,
         (int)BOX_UI_SCENE_BOX_Y, 1, (int)BOX_UI_SCENE_BOX_H, UI_GRID);
    if (selected) {
        fill(fb, (int)BOX_UI_SCENE_BOX_X, (int)BOX_UI_SCENE_BOX_Y,
             3, (int)BOX_UI_SCENE_BOX_H, browse ? UI_YELLOW : UI_CYAN);
    }
    label[0] = 'S';
    if (scene_index == 0U && present_mask == 0U) {
        /* No S2-S5 scenes: the lone base scene reads just "S" (§3.8). */
        label[1] = '\0';
    } else {
        label[1] = (char)('1' + scene_index);
        label[2] = '\0';
    }
    /* Maximum size that fits "S1" in the box (scale 3: 21px glyphs in
     * the 27px-high box), vertically centred. No scene dots (§3.8). */
    text_center(fb, cx, (int)BOX_UI_SCENE_BOX_Y +
                ((int)BOX_UI_SCENE_BOX_H - 7 * 3) / 2, label, fg, 3, 1);
}

static void render_main_controls(uint16_t *fb,
                                 const box_ui_render_state_t *state)
{
    char index[4];
    char volume[4];
    char preset_name[17];
    bool preset_active = state->preset_browse || state->preset_save;
    bool volume_active = state->selected_main_item == BOX_UI_MAIN_VOLUME && state->editing;
    uint32_t preset_color;
    uint32_t volume_color;

    format_preset_index(index, state->preset_index, state->preset_valid);
    format_volume(volume, state->master_volume);
    memset(preset_name, 0, sizeof(preset_name));
    if (state->preset_name) {
        strncpy(preset_name, state->preset_name, sizeof(preset_name) - 1U);
    }
    preset_color = preset_active || state->preset_conflict ? UI_YELLOW :
                   (state->selected_main_item == BOX_UI_MAIN_PRESET ? UI_CYAN : UI_INK);
    volume_color = volume_active ? UI_YELLOW :
                   (state->selected_main_item == BOX_UI_MAIN_VOLUME ? UI_CYAN : UI_INK);
    if (state->selected_main_item == BOX_UI_MAIN_PRESET) {
        fill(fb, HEADER_PRESET_X, HEADER_Y, HEADER_PRESET_W, HEADER_H, UI_CYAN_DIM);
        fill(fb, HEADER_PRESET_X, HEADER_Y, 3, HEADER_H,
             preset_active || state->preset_conflict ? UI_YELLOW : UI_CYAN);
    } else if (state->selected_main_item == BOX_UI_MAIN_VOLUME) {
        fill(fb, HEADER_VOLUME_X, HEADER_Y, HEADER_VOLUME_W, HEADER_H, UI_CYAN_DIM);
        fill(fb, HEADER_VOLUME_X, HEADER_Y, 3, HEADER_H,
             volume_active ? UI_YELLOW : UI_CYAN);
    } else if (state->selected_main_item == BOX_UI_MAIN_GLOBAL) {
        fill(fb, HEADER_SETTINGS_X, HEADER_Y, HEADER_SETTINGS_W, HEADER_H, UI_CYAN_DIM);
        fill(fb, HEADER_SETTINGS_X, HEADER_Y, 3, HEADER_H, UI_CYAN);
    }
    if (!state->preset_save || state->preset_text_visible) {
        /* One line "<number> <name>" at maximum size for the preset box
         * height (scale 3: 21px glyphs in the 27px box), cropped to
         * whatever fits the box width. */
        char line[24];
        const char *name = preset_name; /* may be blank: shown as-is */
        const int scale = 3;
        const int text_x = (int)HEADER_PRESET_X + 5;
        const int max_w = (int)HEADER_PRESET_X + (int)HEADER_PRESET_W - text_x - 2;
        int max_chars = (max_w + 1) / (5 * scale + 1);
        int text_y;

        if (index[0] && name[0]) {
            snprintf(line, sizeof(line), "%s %s", index, name);
        } else {
            snprintf(line, sizeof(line), "%s", index[0] ? index : name);
        }
        if ((int)strlen(line) > max_chars) {
            line[max_chars] = '\0';
        }
        text_y = (int)HEADER_Y + ((int)HEADER_H - 7 * scale) / 2;
        text(fb, text_x, text_y, line, preset_color, scale, 1);
        if (state->preset_dirty && !state->preset_conflict) {
            int dot_x = text_x + text_width(index[0] ? index : line, scale, 1) + 3;
            int dot_y = text_y + (7 * scale - 5) / 2;

            if (dot_x + 5 <= (int)HEADER_PRESET_X + (int)HEADER_PRESET_W - 4) {
                fill(fb, dot_x, dot_y, 5, 5, UI_YELLOW);
            }
        }
    }
    draw_scene_box(fb, state->scene_index,
                   state->selected_main_item == BOX_UI_MAIN_SCENE,
                   state->scene_browse, state->scene_present_mask);
    /* Maximum size for the 2-character readout in the volume box
     * (scale 3: 31px wide, 21px tall in the 40x27 box), centred. */
    text_center(fb, HEADER_VOLUME_X + HEADER_VOLUME_W / 2,
                (int)HEADER_Y + ((int)HEADER_H - 7 * 3) / 2, volume,
                volume_color, 3, 1);
    draw_settings_icon(fb, HEADER_SETTINGS_X + (HEADER_SETTINGS_W - 18) / 2, 22);
    dotted_rule_color(fb, 46,
                      state->global_eq_enabled ? UI_CYAN : UI_GRID);
}

void box_ui_render_main_controls(
    uint16_t *framebuffer,
    const box_ui_render_state_t *state)
{
    if (!framebuffer || !state) {
        return;
    }
    fill(framebuffer, 0, 14, BOX_UI_WIDTH, 33, UI_BG);
    render_main_controls(framebuffer, state);
}

void box_ui_render_main_overlay(uint16_t*fb,const box_ui_render_state_t*state){
    if (!fb || !state) {
        return;
    }
    if (state->enc2_popup) {
        draw_param_overlay(fb, state->enc2_popup_title,
                           state->enc2_popup_value);
    } else if (state->preset_saved) {
        draw_saved_overlay(fb);
    } else if (state->volume_popup) {
        draw_volume_overlay(fb, state->master_volume);
    } else if (state->effects_bypass) {
        draw_bypass_overlay(fb);
    }
}

/* The ADD tile after the pedals: a solid #555555 tile with a centred plus glyph
 * (and cyan selection underline); empty placeholders use the same shape in
 * solid #333333 without a glyph. It opens the ADD EFFECT page. */
static void draw_plus_glyph(uint16_t *fb, int cx, int cy, int arm, uint32_t color)
{
    fill(fb, cx - arm, cy - 2, arm * 2 + 1, 5, color);
    fill(fb, cx - 2, cy - arm, 5, arm * 2 + 1, color);
}

static void draw_effect_slot(uint16_t *fb, int x, int y, int w,
                             bool selected, bool with_plus)
{
    if (!with_plus) {
        /* Non-selectable empty grid placeholder: solid grey, no border. */
        fill_rounded_rect(fb, x, y + 1, w, 37, 6, rgb565(0x333333U));
        return;
    }
    fill_rounded_rect(fb, x, y + 1, w, 37, 6, rgb565(0x555555U));
    draw_plus_glyph(fb, x + w / 2, y + 19, 7, selected ? UI_CYAN : UI_INK);
    if (selected) {
        fill(fb, x + (w - 42) / 2, y + 43, 42, 2, UI_CYAN);
    }
}

/* Horizontal tile layout: the four columns fill the full screen width
 * with the same 10 px gap (widths 72/73/73/72); rows are always left-aligned. */
static int main_tile_layout(uint8_t col, int *width)
{
    static const int ws[4] = { 72, 73, 73, 72 };
    static const int xs[4] = { 0, 82, 165, 248 };

    *width = ws[col & 3U];
    return xs[col & 3U];
}

static void render_main(uint16_t *fb, const box_ui_render_state_t *state)
{
    uint8_t count = state->effect_count > BOX_UI_MAX_EFFECTS ?
                    BOX_UI_MAX_EFFECTS : state->effect_count;
    uint8_t tiles = (uint8_t)(count + (state->effect_slot && count < BOX_UI_MAX_EFFECTS ? 1U : 0U));
    uint8_t i;

    box_ui_render_meter_header(fb, state->input_level, state->output_level);
    dotted_rule_color(fb, 13,
                      state->global_eq_enabled ? UI_CYAN : UI_GRID);
    render_main_controls(fb, state);

    if (count == 0U) {
        text_center(fb, 160, 47, "EMPTY CHAIN", UI_MUTED, 1, 1);
    }
    /* Fixed 2x4 grid, row-major, always left-aligned; unused slots are
     * non-selectable empty placeholders shaped like the ADD tile. */
    for (i = 0U; i < 8U; ++i) {
        uint8_t row = (uint8_t)(i / 4U);
        uint8_t col = (uint8_t)(i % 4U);
        int w;
        int x = main_tile_layout(col, &w);
        int y = 55 + (int)row * 50;
        bool selected = state->selected_main_item == (uint8_t)(BOX_UI_MAIN_EFFECT0 + i);
        bool enabled;
        uint8_t art;
        const char *pack = NULL;

        if (i >= tiles) {
            draw_effect_slot(fb, x, y, w, false, false);
            continue;
        }
        if (i >= count) {
            draw_effect_slot(fb, x, y, w, selected, true);
            continue;
        }
        enabled = state->effect_enabled[i] && !state->effects_bypass;
        art = state->effect_art[i];
        if (art >= BOX_UI_ROLE_COUNT || state->effect_pack_name[i]) {
            pack = state->effect_pack_name[i] && state->effect_pack_name[i][0] ?
                   state->effect_pack_name[i] : "RPK";
            art = 0U;
        }
        draw_effect_art(fb, art, x, y, w, selected, enabled, pack,
                        state->effect_parallel[i]);
        if (state->effect_tripped[i]) {
            /* Bypassed by its time guard: a red mark in the corner. */
            fill(fb, x + w - 8, y + 1, 6, 6, UI_RED);
        }
        if (selected && state->reorder_mode) {
            fill(fb, x + (w - 42) / 2, y + 43, 42, 2, UI_YELLOW);
        }
    }
    if (!state->reorder_mode) {
        /* SAVE sits at the bottom left and is the last item in the cursor
         * order (after the tile grid). Hidden while reordering. */
        char index[4];
        bool save_active = state->preset_conflict || state->preset_save_as;
        bool save_selected = state->selected_main_item == BOX_UI_MAIN_SAVE;
        uint32_t save_color = save_selected ? UI_BG :
                              (save_active ? UI_YELLOW : UI_INK);

        format_preset_index(index, state->preset_index, state->preset_valid);
        if (save_selected) {
            /* Same width as the first tile column (72 px), flush left and
             * touching the bottom edge; top-right corner rounded like a tile. */
            const int r = 6;
            int row;

            for (row = 0; row < r; ++row) {
                int dy2 = 2 * (r - row - 1);
                int inset;

                for (inset = 0; inset < r; ++inset) {
                    int dx2 = 2 * (r - inset - 1);

                    if (dx2 * dx2 + dy2 * dy2 <= 4 * r * r) {
                        break;
                    }
                }
                fill(fb, 0, 150 + row, 72 - inset, 1, UI_CYAN);
            }
            fill(fb, 0, 150 + r, 72, 22 - r, UI_CYAN);
        }
        text_center(fb, 36, 154,
                    state->preset_save_as ? index :
                    (state->preset_conflict ? "SAVE?" : "SAVE"),
                    save_color, 2, 1);
    }
    if (state->reorder_mode) {
        text_center(fb, 160, 156, "TURN MOVE  PUSH DONE  HOLD REMOVE", UI_YELLOW, 1, 1);
    } else if (state->cpu_valid) {
        /* Actual CPU percentage, right-aligned 10 px from the right edge and
         * 5 px from the bottom; only the numeric value is white. "CPU" and "%"
         * are scale 1, the digits are scale 2 with a 6 px gap after "CPU";
         * total width fits a tile (52 px). */
        char num[4];
        uint32_t shown = state->cpu_percent > 99U ? 99U : state->cpu_percent;
        int x = (int)BOX_UI_WIDTH - 10 - 52;

        snprintf(num, sizeof(num), "%02u", (unsigned)shown);
        text(fb, x, 156, "CPU", UI_MUTED, 1, 1);
        text(fb, x + 23, 153, num, 0xFFFFFFU, 2, 1);
        text(fb, x + 47, 156, "%", UI_MUTED, 1, 1);
    } else {
        int x = (int)BOX_UI_WIDTH - 10 - 52;

        text(fb, x, 156, "CPU", UI_MUTED, 1, 1);
        text(fb, x + 23, 153, "--", UI_MUTED, 2, 1);
        text(fb, x + 47, 156, "%", UI_MUTED, 1, 1);
    }
    box_ui_render_main_overlay(fb,state);
}

static void editor_selection(uint16_t *fb, int x, int y, int width,
                             int height, bool editing)
{
    fill(fb, x, y, width, height, UI_CYAN_DIM);
    fill(fb, x, y, 3, height, editing ? UI_YELLOW : UI_CYAN);
}

static void editor_page_indicator(uint16_t *fb,uint32_t page,uint32_t count){
 if(count<=1U)return;
 char label[24];if(page>=count)page=count-1U;
 snprintf(label,sizeof label,"%u / %u",(unsigned)page+1U,(unsigned)count);text_center(fb,160,156,label,UI_CYAN,1,1);
}

static void render_editor(uint16_t *fb, const box_ui_render_state_t *state)
{
    char block_counter[12];
    char subtype_counter[12];
    char selector_value[48];
    const char *block_name = state->page_title ? state->page_title : "BLOCK";
    bool block_selected =
        state->editor_focus == BOX_EDITOR_FOCUS_BLOCK;
    bool state_selected =
        state->editor_focus == BOX_EDITOR_FOCUS_STATE;
    bool type_selected =
        state->editor_focus == BOX_EDITOR_FOCUS_TYPE ||
        state->editor_focus == BOX_EDITOR_FOCUS_MODEL;
    bool enabled = state->selected_effect < BOX_UI_MAX_EFFECTS &&
                   state->effect_enabled[state->selected_effect];
    uint8_t max_rows = state->selector_hidden ? 4U : 3U;
    uint8_t count = state->row_count > max_rows ? max_rows : state->row_count;

    if (!state->rows) {
        count = 0U;
    }
    int first_row_y = state->selector_hidden ? 32 : 61;
    int block_name_x = 34;
    int block_name_w;
    int subtype_counter_w;
    int selector_scale;
    uint8_t i;

    format_counter(block_counter, state->selected_block_index,
                   state->block_count);
    if (block_selected) {
        editor_selection(fb, 8, 3, 216, 28, state->editing);
    }
    if (state_selected) {
        editor_selection(fb, 226, 3, 86, 28, state->editing);
    }
    text(fb, 17, 10, "<", block_selected ? UI_CYAN : UI_MUTED, 2, 2);
    {
        /* Pack names can run to 60 chars: truncate with ".." and drop to
         * scale 1 so the title never overprints the counter/ON-OFF box. */
        char name_buf[24];
        size_t name_len = strlen(block_name);
        int name_scale = 2;
        int name_spacing = 2;
        int name_y = 10;

        if (name_len > sizeof(name_buf) - 1U) {
            memcpy(name_buf, block_name, sizeof(name_buf) - 3U);
            memcpy(name_buf + sizeof(name_buf) - 3U, "..", 3U);
            name_len = sizeof(name_buf) - 1U;
            block_name = name_buf;
        }
        if (text_width(block_name, 2, 2) > 140) {
            name_scale = 1;
            name_spacing = 1;
            name_y = 14;
        }
        text(fb, block_name_x, name_y, block_name,
             block_selected && state->editing ? UI_YELLOW : UI_INK,
             name_scale, name_spacing);
        block_name_w = text_width(block_name, name_scale, name_spacing);
        text(fb, block_name_x + block_name_w + 7, name_y, ">",
             block_selected ? UI_CYAN : UI_MUTED, name_scale, name_spacing);
        (void)name_len;
    }
    text_right(fb, 217, 13, block_counter,
               block_selected ? UI_CYAN : UI_MUTED, 1, 1);
    fill(fb, 225, 8, 1, 18, UI_GRID);
    text_right(fb, 302, 10, enabled ? "ON" : "OFF",
               state_selected ? (state->editing ? UI_YELLOW : UI_CYAN) :
               (enabled ? UI_INK : UI_MUTED), 2, 2);
    dotted_rule(fb, 31);

    if (!state->selector_hidden) {
    if (type_selected) {
        editor_selection(fb, 8, 32, 304, 28, state->editing);
    }
    if (state->selector_is_model) {
        format_compact_counter(subtype_counter, state->subtype_index,
                               state->subtype_count);
        memset(selector_value, 0, sizeof(selector_value));
        if (subtype_counter[0] != '\0') {
            strncpy(selector_value, subtype_counter,
                    sizeof(selector_value) - 1U);
            strncat(selector_value, " ",
                    sizeof(selector_value) - strlen(selector_value) - 1U);
        }
        strncat(selector_value,
                state->subtype_name ? state->subtype_name : "--",
                sizeof(selector_value) - strlen(selector_value) - 1U);
        /* Long model names shrink to scale 1 (as the TYPE branch does)
         * instead of running past the selection box. */
        if (text_width(selector_value, 2, 1) > 285) {
            text(fb, 18, 42, selector_value,
                 type_selected ?
                     (state->editing ? UI_YELLOW : UI_CYAN) : UI_INK,
                 1, 1);
        } else {
            text(fb, 18, 39, selector_value,
                 type_selected ?
                     (state->editing ? UI_YELLOW : UI_CYAN) : UI_INK,
                 2, 1);
        }
    } else {
        text(fb, 18, 39, "TYPE", UI_INK, 2, 1);
        format_counter(subtype_counter, state->subtype_index,
                       state->subtype_count);
        subtype_counter_w = text_width(subtype_counter, 1, 1);
        selector_scale = text_width(state->subtype_name, 2, 1) > 165 ? 1 : 2;
        text_right(fb, 302, 42, subtype_counter,
                   type_selected ? UI_CYAN : UI_MUTED, 1, 1);
        text_right(fb, 292 - subtype_counter_w,
                   selector_scale == 2 ? 39 : 42,
                   state->subtype_name ? state->subtype_name : "--",
                   type_selected && state->editing ? UI_YELLOW : UI_INK,
                   selector_scale, 1);
    }
    dotted_rule(fb, 60);
    }

    for (i = 0U; i < count; ++i) {
        int y = first_row_y + (int)i * 29;
        bool selected =
            state->editor_focus == BOX_EDITOR_FOCUS_PARAMETER &&
            state->selected_row == i;
        bool mutable = state->rows[i].mutable;
        bool mapped = state->rows[i].mapped;
        uint32_t fg = mapped ? UI_RED : (mutable ? UI_INK : UI_MUTED);
        uint32_t value_fg = fg;
        int value_scale = 2;
        int value_right = 302;

        if (selected) {
            editor_selection(fb, 8, y, 304, 28, state->editing);
            if (mutable && state->editing) {
                value_fg = UI_YELLOW;
            } else if (mapped) {
                value_fg = UI_RED;
            } else {
                value_fg = mutable ? UI_CYAN : UI_MUTED;
            }
        }
        if (state->rows[i].counter) {
            int counter_width = text_width(state->rows[i].counter, 1, 1);

            text_right(fb, 302, y + 10, state->rows[i].counter,
                       selected ? UI_CYAN : UI_MUTED, 1, 1);
            value_right -= counter_width + 10;
        }
        if (text_width(state->rows[i].value, 2, 1) > value_right - 100) {
            value_scale = 1;
        }
        text(fb, 18, y + 7,
             state->rows[i].label, fg, 2, 1);
        text_right(fb, value_right, y + (28 - 7 * value_scale) / 2,
                   state->rows[i].value, value_fg, value_scale, 1);
        dotted_rule(fb, y + 28);
    }
    editor_page_indicator(fb, state->parameter_page,
                          state->parameter_page_count);
    if (state->preset_saved) {
        draw_saved_overlay(fb);
    }
}

static void format_eq_steps_compact(char out[12], int steps)
{
    unsigned magnitude = (unsigned)(steps < 0 ? -steps : steps);

    snprintf(out, 12U, "%s%u.%u", steps < 0 ? "-" : "+",
             magnitude / 2U, (magnitude & 1U) ? 5U : 0U);
}

static int global_eq_slider_y(int steps, int limit)
{
    if (steps < -limit) {
        steps = -limit;
    } else if (steps > limit) {
        steps = limit;
    }
    return 87 - steps * 35 / limit;
}

static void render_global_eq(uint16_t *fb,
                             const box_ui_render_state_t *state)
{
    static const int slider_x[BOX_UI_GLOBAL_EQ_BANDS + 1U] = {
        31, 82, 133, 184, 235, 288
    };
    static const char *const slider_names[BOX_UI_GLOBAL_EQ_BANDS + 1U] = {
        "100", "250", "630", "1.6K", "4K", "LEVEL"
    };
    uint8_t selected = state->global_eq_selected;
    uint8_t control;

    if (selected > BOX_UI_GLOBAL_EQ_BANDS + 1U) {
        selected = 0U;
    }
    if (selected == 0U) {
        editor_selection(fb, 8, 3, 304, 28, state->editing);
    } else {
        fill(fb, 8, 3, 3, 28, state->editing ? UI_YELLOW : UI_CYAN);
    }
    text(fb, 18, 10, "GLOBAL EQ", UI_INK, 2, 2);
    fill(fb, 263, 8, 1, 18, UI_GRID);
    text_right(fb, 302, 10, state->global_eq_enabled ? "ON" : "OFF",
               selected == 0U ? UI_CYAN :
               (state->global_eq_enabled ? UI_INK : UI_MUTED), 2, 2);
    dotted_rule(fb, 31);

    fill(fb, 263, 35, 1, 131, UI_GRID);
    for (control = 0U;
         control < BOX_UI_GLOBAL_EQ_BANDS + 1U; ++control) {
        bool is_level = control == BOX_UI_GLOBAL_EQ_BANDS;
        bool is_selected = selected == (uint8_t)(control + 1U);
        int steps = is_level ? state->global_eq_level_steps :
                    state->global_eq_bands[control];
        int limit = is_level ? 24 : 30;
        int handle_y = global_eq_slider_y(steps, limit);
        int x = slider_x[control];
        uint32_t handle_color = is_selected ?
            (state->editing ? UI_YELLOW : UI_CYAN) :
            (state->global_eq_enabled ? UI_CYAN : UI_MUTED);
        uint32_t label_color = is_selected ?
            (state->editing ? UI_YELLOW : UI_CYAN) : UI_MUTED;
        char compact[12];

        if (is_selected) {
            editor_selection(fb, x - 22, 35, is_level ? 47 : 44, 131,
                             state->editing);
        }
        fill(fb, x - 1, 52, 3, 72, UI_GRID);
        fill(fb, x - 5, 52, 11, 1, UI_GRID);
        fill(fb, x - 5, 87, 11, 1, UI_MUTED);
        fill(fb, x - 5, 123, 11, 1, UI_GRID);
        fill(fb, x - 9, handle_y - 2, 19, 5, handle_color);
        text_center(fb, x, 134, slider_names[control], label_color, 1, 1);
        format_eq_steps_compact(compact, steps);
        text_center(fb, x, 149, compact,
                    is_selected ? UI_CYAN : UI_INK, 1, 1);
    }

}

static void render_settings(uint16_t *fb, const box_ui_render_state_t *state)
{
    char counter[12];
    /* The layout fits five rows (y=32, step 24); more would run off-screen. */
    uint8_t count = state->row_count > 5U ? 5U : state->row_count;
    int first_y;
    int row_step;
    int row_h;
    int label_scale;
    int value_scale;
    uint8_t i;

    first_y = 32;
    row_step = 24;
    row_h = 22;
    label_scale = 2;
    value_scale = 2;

    format_counter(counter,
                   state->settings_total ? state->settings_index :
                                           state->selected_row,
                   state->settings_total ? state->settings_total : count);
    text(fb, 8, 6, state->page_title ? state->page_title : "RBOX95 SETTINGS",
         UI_INK, 2, 2);
    text_right(fb, 312, 8, counter, state->editing ? UI_CYAN : UI_MUTED,
               1, 1);
    dotted_rule(fb, 28);
    for (i = 0U; i < count; ++i) {
        int y = first_y + (int)i * row_step;
        bool selected = state->selected_row == i;
        bool mutable = state->rows != NULL && state->rows[i].mutable;
        uint32_t fg = UI_INK;
        uint32_t value_fg = mutable ? UI_INK : UI_YELLOW;
        int row_value_scale = value_scale;
        int row_label_scale = label_scale;
        int value_w;

        if (selected) {
            fill(fb, 8, y, 304, row_h, UI_CYAN_DIM);
            fill(fb, 8, y, 3, row_h,
                 state->editing ? UI_YELLOW : UI_CYAN);
            fg = UI_INK;
            value_fg = mutable ?
                       (state->editing ? UI_YELLOW : UI_CYAN) : UI_YELLOW;
        }
        if (text_width(state->rows[i].value, row_value_scale, 1) > 130) {
            row_value_scale = 1;
        }
        value_w = text_width(state->rows[i].value, row_value_scale, 1);
        if (state->rows[i].label != NULL &&
            text_width(state->rows[i].label, row_label_scale, 1) >
                302 - 18 - value_w - 8) {
            row_label_scale = 1;
        }
        text(fb, 18, y + (row_h - 7 * row_label_scale) / 2,
             state->rows[i].label, fg, row_label_scale, 1);
        if (state->rows != NULL && state->rows[i].label != NULL &&
            state->global_eq_enabled &&
            strcmp(state->rows[i].label, "GLOBAL EQ") == 0) {
            int dot_x = 18 + text_width(state->rows[i].label,
                                        row_label_scale, 1) + 6;

            /* A custom dot stays vertically centered; the font period sits
             * on the baseline and does not produce the requested mark. */
            fill(fb, dot_x, y + row_h / 2 - 5, 6, 6, UI_CYAN);
        }
        text_right(fb, 302,
                   y + (row_h - 7 * row_value_scale) / 2,
                   state->rows[i].value, value_fg, row_value_scale, 1);
    }
}

void box_ui_render(uint16_t *framebuffer,
                       const box_ui_render_state_t *state)
{
    if (!framebuffer || !state) {
        return;
    }
    fill(framebuffer, 0, 0, BOX_UI_WIDTH, BOX_UI_HEIGHT, UI_BG);
    switch (state->view) {
    case BOX_VIEW_EDITOR:
        render_editor(framebuffer, state);
        break;
    case BOX_VIEW_SETTINGS:
        render_settings(framebuffer, state);
        break;
    case BOX_VIEW_GLOBAL_EQ:
        render_global_eq(framebuffer, state);
        break;
    case BOX_VIEW_PICKER:
        render_settings(framebuffer, state);
        dotted_rule(framebuffer, 154);
        text_center(framebuffer, 160, 160, "PUSH CHOOSE   HOLD BACK", UI_MUTED, 1, 1);
        break;
    case BOX_VIEW_ADD:
        render_settings(framebuffer, state);
        dotted_rule(framebuffer, 154);
        text_center(framebuffer, 160, 160, "PUSH CHANGE   HOLD BACK", UI_MUTED, 1, 1);
        break;
    case BOX_VIEW_SCENES:
        render_settings(framebuffer, state);
        dotted_rule(framebuffer, 154);
        text_center(framebuffer, 160, 160, "PUSH SELECT   HOLD BACK", UI_MUTED, 1, 1);
        break;

    case BOX_VIEW_MAIN:
    default:
        render_main(framebuffer, state);
        break;
    }
    if (state->preset_saved && state->view != BOX_VIEW_MAIN &&
        state->view != BOX_VIEW_EDITOR) {
        draw_saved_overlay(framebuffer);
    }
}

void box_ui_render_toast(uint16_t *fb, const char *title, const char *message)
{
    int scale;

    if (!fb) {
        return;
    }
    draw_popup_panel(fb, 0xFFFFFFU);
    text(fb, 20, 82, title ? title : "", 0xFFFFFFU, 2, 1);
    scale = text_width(message, 3, 2) <= 284 ? 3 :
            (text_width(message, 2, 2) <= 284 ? 2 : 1);
    text(fb, 20, scale == 3 ? 112 : 116, message ? message : "",
         0xFFFFFFU, scale, scale == 3 ? 2 : 1);
}

void box_ui_render_controls(uint16_t *fb, const box_ui_control_t *controls,
                                uint8_t count, int selected, bool editing,
                                unsigned first, unsigned total)
{
    /* Three large tiles: names and units at scale 2, values at scale 3. Names use
     * a lighter grey than the header so they stay readable at arm's length. */
    enum { TILE_X = 5, TILE_Y = 65, TILE_W = 100, TILE_H = 92, TILE_STEP = 105, INNER = 88 };
    char label[9];
    uint8_t i;

    if (!fb || !controls) {
        return;
    }
    fill(fb, 0, 61, BOX_UI_WIDTH, 111, UI_BG);
    for (i = 0U; i < count && i < BOX_UI_CONTROLS_PER_PAGE; ++i) {
        const box_ui_control_t *c = &controls[i];
        int x = TILE_X + (int)i * TILE_STEP;
        bool active = selected == (int)i;
        bool edit = active && editing;
        int scale;

        if (edit) {
            fill(fb, x, TILE_Y, TILE_W, TILE_H, UI_CYAN_DIM);
        }
        if (active) {
            fill(fb, x, TILE_Y, TILE_W, 2, UI_CYAN);
            fill(fb, x, TILE_Y + TILE_H - 2, TILE_W, 2, UI_CYAN);
            fill(fb, x, TILE_Y, 2, TILE_H, UI_CYAN);
            fill(fb, x + TILE_W - 2, TILE_Y, 2, TILE_H, UI_CYAN);
        } else if (i > 0U) {
            fill(fb, x - 3, TILE_Y + 8, 1, TILE_H - 16, UI_GRID);
        }
        snprintf(label, sizeof(label), "%s", c->label ? c->label : "");
        text(fb, x + 6, TILE_Y + 7, label, c->mapped ? UI_CYAN : UI_LABEL, 2, 1);
        scale = text_width(c->value, 3, 3) <= INNER ? 3 :
                (text_width(c->value, 2, 2) <= INNER ? 2 : 1);
        text(fb, x + 6, TILE_Y + (scale == 3 ? 29 : 32), c->value,
             edit ? UI_CYAN : UI_INK, scale, scale);
        if (!c->hint) {
            text(fb, x + 6, TILE_Y + 56, c->unit, UI_LABEL, 2, 2);
        }
        if (c->hint) {
            text(fb, x + 6, TILE_Y + 56, c->hint, UI_MUTED, 1, 1);
        }
        if (c->hint2) {
            text(fb, x + 6, TILE_Y + 66, c->hint2, UI_MUTED, 1, 1);
        }
        if (c->mapped) {
            text_right(fb, x + TILE_W - 6, TILE_Y + 56, "E2", UI_CYAN, 2, 2);
        }
        fill(fb, x + 6, TILE_Y + 78, INNER, 6, UI_GRID);
        fill(fb, x + 6, TILE_Y + 78, (INNER * (int)c->fill + 127) / 255, 6,
             active ? UI_CYAN : UI_INK);
    }
    if (total > BOX_UI_CONTROLS_PER_PAGE) {
        /* Page dots centred under the tiles; very long lists show "page / pages". */
        unsigned pages = (total + BOX_UI_CONTROLS_PER_PAGE - 1U) / BOX_UI_CONTROLS_PER_PAGE;
        unsigned page = first / BOX_UI_CONTROLS_PER_PAGE;

        if (pages <= 16U) {
            int x = (int)BOX_UI_WIDTH / 2 - ((int)pages * 12 - 6) / 2;
            unsigned k;

            for (k = 0U; k < pages; ++k) {
                fill(fb, x + (int)k * 12, 162, 6, 6, k == page ? UI_CYAN : UI_GRID);
            }
        } else {
            char label[16];

            snprintf(label, sizeof(label), "%u / %u", page + 1U, pages);
            text_center(fb, (int)BOX_UI_WIDTH / 2, 161, label, UI_LABEL, 1, 1);
        }
    }
}
