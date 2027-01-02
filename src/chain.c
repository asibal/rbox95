/*
 * rbox95: a customizable factory-style effect chain Box App (GPL-3.0 licensed).
 *
 * The App owns the audio graph. The chain starts empty; effects are added from the ADD EFFECT
 * page (up to CG_MAX_FX): the five factory engines (Gate, Comp, Resona/AMP, NAM, Cab, each at
 * most once) plus installed RPK effects, each enabled or disabled independently and movable in
 * the chain. The last main-page tile is ADD; it opens the ADD EFFECT page where the effect to
 * add is picked. App-owned preset slots in app_store replace platform presets, which are
 * suspended while the App owns audio.
 *
 * Pages: main, effect editor, settings, Global EQ, the RPK picker and ADD EFFECT.
 * Settings > SOLO EFFECT runs one picked effect on its own (factory engines in the
 * graph editor; RPK packs after a reboot, on their own screen as the preset).
 * Encoder 1: turn moves, click confirms/edits, double click saves, long press goes home (or
 * starts a pedal move on the main page; on SAVE it starts Save As: the tile shows the target
 * preset number, turn changes it, click saves there). Encoder 2: turn changes the mapped parameter (or the
 * master volume when nothing is mapped; in an effect editor it always turns the master volume),
 * press and long press run the actions chosen in Settings; long press on a parameter maps
 * Encoder 2.
 */
#include <resona/libc.h>
#include <resona/math.h>
#include <resona/platform.h>

#include "chain_graph.h"
#include "chain_store.h"
#include "preset_migrate.h" /* TEMPORARY preset-data migration */
#include "renderer.h"

#define ENGINES 5U
#define MODEL_BANKS 3U
#define MODEL_SLOTS 30U
#define NONE 0xFFU
#define BLINK_MS 350U
#define SCENE_COUNT BOX_UI_SCENE_COUNT
#define SAVED_MS 1500U
#define POPUP_MS 1500U
#define LED_PULSE_MS 350U
#define LED_BYPASS_FLASH_MS 200U
#define TIMER_POLL 1U
#define TIMER_STORE 2U /* stepped app-store writes (one flash write per tick) */
#define TIMER_STEP 3U  /* coalesced rapid preset steps (knob-rest load) */
#define TIMER_MODEL 4U /* coalesced model/variant scroll (knob-rest recreate) */
#define TIMER_CPU 5U   /* one-shot CPU recording 1s after an add/remove */
#define STEP_DEBOUNCE_MS 350U
#define MODEL_DEBOUNCE_MS 350U
#define PACK_MAX 37U /* catalog entries: 5 factory engines + up to 32 installed packs */
#define TOAST_MS 2500U

enum { MAIN_PRESET, MAIN_SCENE, MAIN_VOLUME, MAIN_GLOBAL, MAIN_SAVE, MAIN_EFFECT0 };
enum { GESTURE_PRESS, GESTURE_LONG, GESTURE_COUNT };
enum {
    ACTION_PRESET_UP, ACTION_PRESET_DOWN, ACTION_GATE, ACTION_COMP, ACTION_RESONA, ACTION_NAM,
    ACTION_CAB, ACTION_BYPASS, ACTION_NONE, ACTION_GLOBAL_EQ, ACTION_SCENE,
    ACTION_CC127, ACTION_COUNT
};
enum {
    SETTING_GLOBAL_EQ, SETTING_LOOPBACK, SETTING_BLUETOOTH, SETTING_BT_VOLUME,
    SETTING_USB_VOLUME,
    SETTING_INPUT_GAIN, SETTING_MIDI_CHANNEL, SETTING_ENC2_PRESS, SETTING_ENC2_LONG,
    SETTING_USB_OUT, SETTING_MUTE_WET, SETTING_SOLO, SETTING_FIRMWARE,
    SETTING_BOX_VERSION, SETTING_CPU_MEM,
    SETTING_BLE_MIDI, SETTING_RELOAD, SETTING_RESTART, SETTING_MIGRATE,
    SETTING_COUNT
};
enum { MAP_EFFECT = 0, MAP_GLOBAL_EQ = 1 };
enum {
    ADD_EFFECT, ADD_ADD, ADD_COUNT
};
enum {
    SCENES_ADD, SCENES_DELETE, SCENES_ROW_COUNT
};
enum { PACK_OK, PACK_NO_ID, PACK_INVALID, PACK_PRESENT };

static const char *const g_engine_titles[ENGINES] = {"GATE", "COMP", "RESONA", "NAM", "CAB"};
static const uint8_t g_engine_rows[ENGINES] = {2U, 6U, 7U, 4U, 3U};
static const char *const g_setting_names[SETTING_COUNT] = {
    "GLOBAL EQ", "LOOPBACK", "BT", "BT VOLUME", "USB VOLUME",
    "INPUT GAIN", "MIDI CHANNEL", "ENC2 PRESS", "ENC2 LONG", "USB OUT", "MUTE MODE",
    "SOLO EFFECT", "FIRMWARE", "BOX VERSION", "CPU/MEM",
    "BLE MIDI", "RELOAD EFFECTS", "RESTART DEVICE", "MIGRATE PRESETS",
};
static const char *const g_action_names[ACTION_COUNT] = {
    "PRESET +", "PRESET -", "GATE", "COMP", "RESONA", "NAM", "CAB", "BYPASS", "NONE", "GLOBAL EQ",
    "SCENE", "CC 127",
};
static const uint8_t g_default_actions[GESTURE_COUNT] = {ACTION_PRESET_UP, ACTION_NONE};

_Static_assert(SETTING_COUNT <= BOX_UI_MAX_ROWS, "settings rows must fit the renderer buffers");
_Static_assert(CG_MAX_FX + 1U <= BOX_UI_MAX_EFFECTS, "the chain and ADD tile must fit the renderer");
_Static_assert(CG_MAX_PARAMS <= BOX_UI_MAX_ROWS, "parameter rows must fit the renderer");

static const resona_platform *P;
static uint16_t *g_fb;
static uint32_t g_stride;
static resona_device_info g_dev;

/* platform mirrors */
static int g_volume;
static uint32_t g_eq_enabled;
static int8_t g_eq_bands[BOX_UI_GLOBAL_EQ_BANDS];
static int8_t g_eq_level;

/* models per bank (Resona, NAM, Cab) */
static uint32_t g_model_ids[MODEL_BANKS][MODEL_SLOTS];
static char g_model_names[MODEL_BANKS][MODEL_SLOTS][24];
static uint32_t g_model_count[MODEL_BANKS];

/* Add-catalog entries: the five factory engines first (is_factory, engine set),
 * then the installed packs (id set). One list drives the picker, the ADD page
 * and the web editor's GET_PACKS/ADD_PACK commands. */
typedef struct {
    uint32_t entry;
    char id[CG_PACK_ID_BYTES + 1U];
    char label[24];
    char raw[24]; /* entry_info.name verbatim, for the catalog fallback */
    uint8_t state;
    uint8_t is_factory;
    uint8_t engine; /* RESONA_ENGINE_* when is_factory */
} pack_item_t;
static pack_item_t g_packs[PACK_MAX];
static uint8_t g_pack_count;
static bool g_pack_create_unsupported;
/* User-supplied catalog IDs (persisted in app_store, max CS_USER_CATALOG_MAX),
 * taught to the box from the web editor; checked before the compiled catalog. */
static cs_catalog_entry_t g_user_catalog[CS_USER_CATALOG_MAX];
static uint8_t g_user_catalog_count;
/* User-supplied custom MIDI CC bindings (persisted in app_store, max
 * CS_MIDI_MAP_MAX), configured from the web editor's Device Manager. */
static cs_midi_map_entry_t g_custom_midi[CS_MIDI_MAP_MAX];
static uint8_t g_custom_midi_count;

/* view state */
static box_view_t g_view;
static uint8_t g_selected_main_item;
static uint8_t g_selected_effect;
static uint8_t g_tile_first;
static uint8_t g_selected_row;
static box_editor_focus_t g_editor_focus;
static uint8_t g_editor_page;
static uint8_t g_settings_selected;
static uint8_t g_global_eq_selected;
static uint8_t g_gesture_actions[GESTURE_COUNT];
static int g_model_edit = -1;

/* Pending model/variant scroll: editor detents update the displayed target
 * (g_model_edit) immediately but the expensive cg_recreate runs once when
 * the knob rests (TIMER_MODEL) or is flushed by save/scene/home/WX paths. */
static bool g_model_pending;
static uint8_t g_model_pending_fx;
static bool g_model_pending_model;  /* g_model_pending_idx is valid */
static int g_model_pending_idx;     /* bank position */
static bool g_model_pending_variant; /* g_model_pending_var is valid */
static uint8_t g_model_pending_var;
/* Rapid preset steps (Enc2 PRESET+/-): first detent loads immediately; a
 * detent arriving within STEP_DEBOUNCE_MS of the previous step is coalesced
 * into g_step_target and loaded when the knob rests (TIMER_STEP). */
static bool g_step_pending;
static int g_step_target = -1;
static uint32_t g_last_step_ms;

static void model_pending_flush(void);
static void model_pending_cancel(void);
static bool g_editing;
static bool g_reorder_mode;
static bool g_preset_browse;
static bool g_preset_save;
static bool g_preset_conflict;
static bool g_preset_save_as;
static bool g_preset_saved;
static uint32_t g_preset_saved_until;
static int g_preset_target;
static int g_preset_slot;
static int g_bypass;
static bool g_usb_split;
static bool g_mute_wet;
/* Reboot-solo (Settings > SOLO EFFECT with an RPK pack): persisted in the
 * settings record so the mode survives the reboot into it and back. */
static bool g_solo_cfg_active;
static uint32_t g_solo_cfg_entry;
static bool g_solo_cfg_has_snapshot; /* legacy: only ever cleared now (see init) */
static bool g_solo_mode; /* running after reboot, preset-chain solo */
static bool g_solo_active; /* a factory-engine solo is running (editor page) */
static bool g_solo_saved_dirty; /* preset-dirty flag snapshot for solo restore */
static bool g_solo_edit_pending;
static bool g_solo_edit_seen;
static bool g_solo_screen_started;
static uint32_t g_solo_edit_t0;
static bool g_preset_dirty;
static bool g_tables_dirty; /* scene tables (or post-import state) diverge from the stored slot */
static int g_stored_bypass; /* bypass byte of the stored active slot, as loaded/last saved */
static bool g_slot_used[CS_MAX_SLOTS];
static char g_slot_names[CS_MAX_SLOTS][17];
static uint8_t g_preset_settings[CS_PRESET_SETTINGS_MAX];
static uint8_t g_preset_settings_len;
static bool g_preset_text_visible = true;
static uint32_t g_preset_blink_next;
/* Scenes (SCENES-SPEC.md): the S box behaves like the preset header
 * (focus, click, turn to scroll the target, click to apply). Scene
 * numbers are 1..5; g_scene_index is the applied scene, g_scene_target
 * the one shown while browsing. Optional scenes are held logically as
 * full absolute enabled+Q values per effect, expanded from the stored
 * union section on load and recompressed on save. */
static uint8_t g_scene_index = 1U;
static uint8_t g_scene_target = 1U;
static bool g_scene_browse;
static uint8_t g_base_count;
static uint8_t g_base_enabled[CG_MAX_FX];
static uint16_t g_base_q[CG_MAX_FX][CG_MAX_PARAMS];
static uint8_t g_scene_present[CS_SCENE_COUNT];
static uint8_t g_scene_enabled[CS_SCENE_COUNT][CG_MAX_FX];
static uint16_t g_scene_q[CS_SCENE_COUNT][CG_MAX_FX][CG_MAX_PARAMS];
typedef struct {
    uint8_t fx;
    uint8_t flags; /* bit0: enabled is in the union */
    uint8_t n;
    uint8_t idx[CG_MAX_PARAMS];
} scene_union_t;
static scene_union_t g_scene_union[CG_MAX_FX];
static uint8_t g_scene_union_count;
/* Optional preset setting SCENE_FADE_SPEED (parsed from g_preset_settings) and the
 * active scene-parameter fade. All changed parameters interpolate in
 * parallel over g_fade_speed_ms; g_fade_mask marks which Q values are in
 * flight and g_fade_start_q keeps each parameter's start Q. */
static uint16_t g_fade_speed_ms;
static uint16_t g_fade_start_q[CG_MAX_FX][CG_MAX_PARAMS];
static uint16_t g_fade_mask[CG_MAX_FX];
static uint32_t g_fade_start_ms;
static uint16_t g_fade_duration_ms;
static bool g_fade_active;
static void scene_fade_cancel(void);
static void scene_fade_finish(void);
static void scene_fade_step(uint32_t t);
/* BLE MIDI peer as far as the platform lets us know: any message seen on
 * the BLE port this boot, plus identity from a SysEx identity reply. */
static bool g_ble_midi_seen;
static uint8_t g_ble_midi_last_ch;

/* Encoder 2 mapping: effect parameter (App-owned) or Global EQ (App-owned). */
static bool g_enc2_effect_valid;
static uint8_t g_enc2_effect;
static uint8_t g_enc2_param;
static bool g_enc2_map_valid;
static uint8_t g_enc2_map_kind;
static uint8_t g_enc2_map_row;
static char g_enc2_popup_title[32];
static char g_enc2_popup_value[16];
static uint32_t g_enc2_popup_until;
static uint32_t g_volume_popup_until;
/* ENC2 CC 127 action alternates between 0 and 127 on each trigger. Starts at
 * 0 so the first trigger sends 127. */
static uint8_t g_cc127_value;
static uint32_t g_led_until;
static uint32_t g_led_pulse;
static box_ui_render_state_t g_main_state;
static bool g_meter_valid;
static uint8_t g_meter_in, g_meter_out;
static bool g_dirty = true;
static const char *g_toast;
static uint32_t g_toast_until;

/* ADD page */
static uint8_t g_add_selected;
static uint8_t g_scenes_selected;
static bool g_restart_confirm;
static int g_add_pack = -1;
static uint8_t g_picker_selected;

static uint32_t now(void)
{
    return P->millis();
}

static int clamp_int(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static uint8_t step_index_clamped(uint8_t current, int delta, uint8_t count)
{
    return count == 0U ? 0U : (uint8_t)clamp_int((int)current + delta, 0, (int)count - 1);
}

static void show_toast(const char *message)
{
    g_toast = message;
    g_toast_until = now() + TOAST_MS;
    g_dirty = true;
}

static const char *error_label(int rc, bool move)
{
    switch (rc) {
    case RESONA_ERR_PACK_ID: return "PACK NOT FOUND";
    case RESONA_ERR_PACK_VERSION: return "PACK VERSION";
    case RESONA_ERR_PACK_CRC: return "PACK CHANGED";
    case RESONA_ERR_PACK_AMBIGUOUS: return "PACK AMBIGUOUS";
    case RESONA_ERR_PACK_FORMAT: return "INVALID PACK";
    case RESONA_ERR_PACK_TARGET: return "PACK TARGET";
    case RESONA_ERR_NO_MEMORY: return "NO MEMORY";
    case RESONA_ERR_BUDGET: return "NOT ENOUGH CPU";
    case RESONA_ERR_FULL: return move ? "CHAIN FULL" : "NO SPACE";
    case RESONA_ERR_UNSUPPORTED: return "NOT SUPPORTED";
    default: return move ? "MOVE FAILED" : "CHANGE FAILED";
    }
}

/* ---- chain accessors ------------------------------------------------------------ */

static uint8_t effect_count(void)
{
    return g_fx_count;
}

static fx_t *effect_at(uint8_t e)
{
    return e < g_fx_count ? &g_fx[e] : NULL;
}

static bool effect_builtin(uint8_t e)
{
    fx_t *x = effect_at(e);

    return x && x->kind == FX_KIND_FACTORY &&
           x->engine >= RESONA_ENGINE_GATE && x->engine <= RESONA_ENGINE_CAB;
}

static uint32_t effect_engine(uint8_t e)
{
    fx_t *x = effect_at(e);

    return effect_builtin(e) ? x->engine : RESONA_ENGINE_NONE;
}

static bool effect_is_pack(uint8_t e)
{
    fx_t *x = effect_at(e);

    return x && x->kind == FX_KIND_PACK;
}

static bool effect_removable(uint8_t e)
{
    /* Any slot may be removed, factory engines included: the chain starts
     * empty, so everything in it was added deliberately and can go again. */
    return effect_at(e) != NULL;
}

static bool factory_in_chain(uint32_t engine)
{
    for (uint8_t i = 0U; i < g_fx_count; ++i) {
        if (g_fx[i].kind == FX_KIND_FACTORY && g_fx[i].engine == engine) {
            return true;
        }
    }
    return false;
}

static bool effect_enabled(uint8_t e)
{
    fx_t *x = effect_at(e);

    return x && x->enabled;
}

/* True for both effects of the active parallel pair (the PARALLEL preset
 * setting pair, when both blocks exist and are enabled). */
static bool effect_parallel_active(uint8_t e)
{
    uint8_t block = cg_parallel_block();

    if (g_bypass != 0) {
        return false;
    }
    if (block < 1U || block >= g_fx_count) {
        return false;
    }
    if (e != (uint8_t)(block - 1U) && e != block) {
        return false;
    }
    return g_fx[block - 1U].enabled && g_fx[block - 1U].handle != 0U &&
           g_fx[block].enabled && g_fx[block].handle != 0U;
}

static const char *effect_title(uint8_t e)
{
    fx_t *x = effect_at(e);

    if (!x) {
        return "EFFECT";
    }
    if (effect_builtin(e)) {
        return g_engine_titles[x->engine - RESONA_ENGINE_GATE];
    }
    if (x->missing) {
        return "MISSING RPK";
    }
    return x->name[0] ? x->name : "RPK";
}

static int model_bank(uint8_t e)
{
    uint32_t engine = effect_engine(e);

    return engine >= RESONA_ENGINE_AMP && engine <= RESONA_ENGINE_CAB ?
           (int)(engine - RESONA_ENGINE_AMP) : -1;
}

static bool effect_has_model(uint8_t e)
{
    return model_bank(e) >= 0;
}

static uint8_t effect_variant_count(uint8_t e)
{
    return effect_engine(e) == RESONA_ENGINE_GATE ? 2U : 1U;
}

static uint8_t effect_row_count(uint8_t e)
{
    fx_t *x = effect_at(e);
    uint32_t n;

    if (!x) {
        return 0U;
    }
    n = x->param_count;
    if (effect_builtin(e) && n > g_engine_rows[x->engine - RESONA_ENGINE_GATE]) {
        n = g_engine_rows[x->engine - RESONA_ENGINE_GATE];
    }
    return (uint8_t)(n < BOX_UI_MAX_ROWS ? n : BOX_UI_MAX_ROWS);
}

static uint8_t main_tile_count(void)
{
    /* Pedals and the ADD tile; the ADD tile is hidden outside S1 (§3.5). */
    return (uint8_t)(g_fx_count + (g_scene_index == 1U ? 1U : 0U));
}

static bool effect_slot_selected(void)
{
    return g_selected_main_item == MAIN_EFFECT0 + g_fx_count;
}

/* ---- sync ---------------------------------------------------------------------- */

/* The entry list is enumerated once by scan_entries() (below, with the pack
 * catalog), which fills both the model banks and the pack catalog. */

static void sync_platform(void)
{
    int32_t iv;

    if (P->setting_get(RESONA_SETTING_VOLUME, &iv) == RESONA_OK) {
        g_volume = iv;
    }
    P->global_eq_get(&g_eq_enabled, g_eq_bands, &g_eq_level);
}

static void midi_channel_refresh(void); /* defined with midi_channel_ok below */

static void refresh_chain(void)
{
    bool changed = false;

    midi_channel_refresh(); /* cached MIDI channel, refreshed on this 500 ms poll */

    for (uint8_t i = 0U; i < g_fx_count; ++i) {
        uint8_t fault = g_fx[i].fault;

        cg_refresh(&g_fx[i]);
        if (g_fx[i].fault != fault) {
            changed = true;
        }
    }
    if (g_selected_main_item >= MAIN_EFFECT0 + main_tile_count()) {
        g_selected_main_item = MAIN_EFFECT0 + main_tile_count() - 1U;
    }
    if (g_selected_effect >= g_fx_count) {
        g_selected_effect = g_fx_count ? (uint8_t)(g_fx_count - 1U) : 0U;
    }
    if (g_reorder_mode && g_selected_main_item >= MAIN_EFFECT0 + g_fx_count) {
        g_reorder_mode = false;
    }
    if (g_view == BOX_VIEW_EDITOR && g_fx_count == 0U) {
        g_view = BOX_VIEW_MAIN;
        g_editing = false;
    }
    if (changed) {
        g_dirty = true;
    }
}

/* The model list position of the effect's selected model, or -1 (auto/no model). */
static int model_selected(uint8_t e)
{
    int bank = model_bank(e);
    fx_t *x = effect_at(e);

    if (bank < 0 || !x || x->model >= MODEL_SLOTS) {
        return -1;
    }
    for (uint32_t i = 0; i < g_model_count[bank]; ++i) {
        if (RESONA_ENTRY_INDEX(g_model_ids[bank][i]) == (uint32_t)x->model) {
            return (int)i;
        }
    }
    return -1;
}

static int model_browse_origin(uint8_t e)
{
    int sel = model_selected(e);
    int bank = model_bank(e);

    return sel >= 0 ? sel : (bank >= 0 && g_model_count[bank] ? 0 : -1);
}

/* ---- parameters ---------------------------------------------------------------- */

static bool param_norm_get(uint8_t e, uint8_t i, float *norm)
{
    fx_t *x = effect_at(e);

    return x && cg_param_norm(x, i, norm);
}

static int param_norm_set(uint8_t e, uint8_t i, float norm)
{
    fx_t *x = effect_at(e);

    return x ? cg_param_set_norm(x, i, norm) : -1;
}

static uint8_t param_percent(uint8_t e, uint8_t i)
{
    float n = 0.0f;

    (void)param_norm_get(e, i, &n);
    return (uint8_t)clamp_int((int)(n * 100.0f + 0.5f), 0, 100);
}

static int cab_level_tenths(uint8_t e)
{
    float n = 0.5f;

    (void)param_norm_get(e, 2U, &n);
    return (int)(n * 240.0f + 0.5f) - 120;
}

static bool nudge_effect_param(uint8_t e, uint32_t index, int delta)
{
    fx_t *x = effect_at(e);
    bool ok = x && delta != 0 && cg_param_nudge(x, index, delta) == RESONA_OK;

    if (ok) {
        g_dirty = true;
    }
    return ok;
}

static int set_volume(int v)
{
    return P->setting_set(RESONA_SETTING_VOLUME, clamp_int(v, 0, 100)) == RESONA_OK ? 0 : -1;
}

static void toggle_effect(uint8_t e)
{
    fx_t *x = effect_at(e);
    bool old;

    if (!x) {
        return;
    }
    old = x->enabled != 0U;
    x->enabled = old ? 0U : 1U;
    if (cg_rebuild(g_bypass != 0) != RESONA_OK) {
        x->enabled = old ? 1U : 0U;
        (void)cg_rebuild(g_bypass != 0);
        show_toast("CHAIN REBUILD FAILED");
        return;
    }
    g_dirty = true;
    if (!g_solo_active) {
        g_preset_dirty = true;
    }
}

static int eq_apply(bool persist)
{
    return P->global_eq_set(g_eq_enabled, g_eq_bands, g_eq_level, persist ? 1U : 0U) == RESONA_OK ? 0 : -1;
}

/* ---- Encoder 2 mapping --------------------------------------------------------- */

static bool eq_mapped(void)
{
    return g_enc2_map_valid && g_enc2_map_kind == MAP_GLOBAL_EQ;
}

static bool effect_mapped(void)
{
    return !eq_mapped() && g_enc2_effect_valid && g_enc2_effect < g_fx_count;
}

static bool effect_param_mapped(uint8_t e, uint32_t index)
{
    return effect_mapped() && g_enc2_effect == e && g_enc2_param == index;
}

static bool enc2_mapped(void)
{
    return eq_mapped() || effect_mapped();
}

/* ---- formatting ---------------------------------------------------------------- */

static void set_row(box_ui_row_t rows[BOX_UI_MAX_ROWS], uint8_t row, const char *label,
                    const char *value, bool mutable_)
{
    rows[row].label = label;
    rows[row].value = value;
    rows[row].counter = NULL;
    rows[row].mutable = mutable_;
    rows[row].mapped = false;
}

static void format_percent(char out[16], uint8_t value)
{
    snprintf(out, 16U, "%u", (unsigned)value);
}

static void format_db_tenths(char out[16], int tenths)
{
    unsigned magnitude = (unsigned)(tenths < 0 ? -tenths : tenths);

    snprintf(out, 16U, "%s%u.%u DB", tenths < 0 ? "-" : "", magnitude / 10U, magnitude % 10U);
}

static void format_knob_tenths(char out[16], uint8_t value)
{
    snprintf(out, 16U, "%u.%u", (unsigned)value / 10U, (unsigned)value % 10U);
}

static void format_pm10_db(char out[16], uint8_t raw)
{
    format_db_tenths(out, ((int)raw - 50) * 2);
}

static void format_ratio(char out[16], uint8_t raw)
{
    int tenths = 10 + (int)raw * 190 / 100;

    snprintf(out, 16U, "%d.%d:1", tenths / 10, tenths % 10);
}

static void format_eq_steps(char out[16], int steps)
{
    unsigned magnitude = (unsigned)(steps < 0 ? -steps : steps);

    snprintf(out, 16U, "%s%u.%u", steps < 0 ? "-" : "+", magnitude / 2U,
             (magnitude & 1U) ? 5U : 0U);
}

static void format_ir_cut_frequency(char out[16], uint8_t param, uint8_t raw)
{
    float minimum = param == 0U ? 20.0f : 2000.0f;
    float maximum = param == 0U ? 500.0f : 20000.0f;
    float frequency = resona_expf(resona_logf(minimum) + ((float)raw / 100.0f) *
                                  (resona_logf(maximum) - resona_logf(minimum)));
    unsigned hz = (unsigned)(frequency + 0.5f);

    if (param == 0U && frequency < 100.0f) {
        unsigned tenths_hz = (unsigned)(frequency * 10.0f + 0.5f);

        if ((tenths_hz % 10U) == 0U) {
            snprintf(out, 16U, "%u HZ", tenths_hz / 10U);
        } else {
            snprintf(out, 16U, "%u.%u HZ", tenths_hz / 10U, tenths_hz % 10U);
        }
    } else if (hz >= 10000U) {
        unsigned tenths_khz = (hz + 50U) / 100U;

        if ((tenths_khz % 10U) == 0U) {
            snprintf(out, 16U, "%u KHZ", tenths_khz / 10U);
        } else {
            snprintf(out, 16U, "%u.%u KHZ", tenths_khz / 10U, tenths_khz % 10U);
        }
    } else {
        snprintf(out, 16U, "%u HZ", hz);
    }
}

static void format_pack_value(char out[16], const resona_effect_param *pi, float v)
{
    int tenths;
    const char *sign;

    if (pi->flags & RESONA_PARAM_TOGGLE) {
        snprintf(out, 16U, "%s", v > pi->min ? "ON" : "OFF");
        return;
    }
    if (pi->flags & RESONA_PARAM_CHOICE) {
        snprintf(out, 16U, "%d", (int)v);
        return;
    }
    tenths = (int)(v * 10.0f + (v >= 0.0f ? 0.5f : -0.5f));
    sign = tenths < 0 ? "-" : "";
    if (tenths < 0) {
        tenths = -tenths;
    }
    if (tenths % 10 == 0 || tenths >= 10000) {
        snprintf(out, 16U, "%s%d %s", sign, tenths / 10, pi->unit);
    } else {
        snprintf(out, 16U, "%s%d.%d %s", sign, tenths / 10, tenths % 10, pi->unit);
    }
    for (char *c = out; *c; ++c) {
        if (*c >= 'a' && *c <= 'z') {
            *c = (char)(*c - 'a' + 'A');
        }
    }
}

/* Row labels point at this stable metadata storage for the current build. */
static resona_effect_param g_row_info[BOX_UI_MAX_ROWS];

static uint8_t build_editor_rows(uint8_t e, box_ui_row_t rows[BOX_UI_MAX_ROWS],
                                 char values[BOX_UI_MAX_ROWS][16])
{
    fx_t *x = effect_at(e);
    uint8_t n = effect_row_count(e);
    uint32_t engine = effect_engine(e);
    uint8_t p[6];

    if (!x) {
        return 0U;
    }
    if (!effect_builtin(e)) {
        uint8_t shown = 0U;

        for (uint8_t i = 0U; i < n; ++i, ++shown) {
            memset(&g_row_info[i], 0, sizeof(g_row_info[i]));
            if (cg_param_info(x, i, &g_row_info[i]) != RESONA_OK) {
                break;
            }
            g_row_info[i].name[sizeof(g_row_info[i].name) - 1U] = '\0';
            g_row_info[i].unit[sizeof(g_row_info[i].unit) - 1U] = '\0';
            format_pack_value(values[i], &g_row_info[i], cg_param_value(x, i));
            set_row(rows, i, g_row_info[i].name, values[i], true);
        }
        return shown;
    }
    if (engine == RESONA_ENGINE_AMP) {
        for (uint8_t i = 0U; i < n; ++i) {
            resona_effect_param *info = &g_row_info[i];
            float norm;
            uint8_t value;

            if (cg_param_info(x, i, info) != RESONA_OK ||
                !cg_param_norm(x, i, &norm)) {
                return i;
            }
            info->name[sizeof(info->name) - 1U] = '\0';
            info->unit[sizeof(info->unit) - 1U] = '\0';
            value = (uint8_t)clamp_int((int)(norm * 100.0f + 0.5f), 0, 100);
            if (strcmp(info->unit, "dB") == 0) {
                format_pm10_db(values[i], value);
            } else if (strcmp(info->name, "LEVEL") == 0) {
                format_percent(values[i], value);
            } else {
                format_knob_tenths(values[i], value);
            }
            set_row(rows, i, info->name, values[i], true);
        }
        return n;
    }
    for (uint8_t i = 0U; i < n && i < 6U; ++i) {
        p[i] = param_percent(e, i);
    }
    switch (engine) {
    case RESONA_ENGINE_GATE:
        if (n < 2U) return 0U;
        if (x->variant == 1U) {
            format_db_tenths(values[0], -60 + (int)p[0] * 120 / 100);
            snprintf(values[1], 16U, "%u MS", (unsigned)(20U + (uint32_t)p[1] * 280U / 100U));
            set_row(rows, 0U, "SENSITIVITY", values[0], true);
        } else {
            snprintf(values[0], 16U, "%d DB", -100 + (int)p[0]);
            snprintf(values[1], 16U, "%u MS", (unsigned)(5U + (uint32_t)p[1] * 95U / 100U));
            set_row(rows, 0U, "THRESHOLD", values[0], true);
        }
        set_row(rows, 1U, "RELEASE", values[1], true);
        return 2U;
    case RESONA_ENGINE_COMP:
        if (n < 6U) return 0U;
        format_db_tenths(values[0], -600 + (int)p[0] * 6);
        format_ratio(values[1], p[1]);
        format_db_tenths(values[2], (int)p[2] * 240 / 100);
        snprintf(values[3], 16U, "%u MS", (unsigned)p[3] * 200U / 100U);
        snprintf(values[4], 16U, "%u MS", (unsigned)p[4] * 1000U / 100U);
        format_db_tenths(values[5], -240 + (int)p[5] * 48 / 10);
        set_row(rows, 0U, "THRESHOLD", values[0], true);
        set_row(rows, 1U, "RATIO", values[1], true);
        set_row(rows, 2U, "KNEE", values[2], true);
        set_row(rows, 3U, "ATTACK", values[3], true);
        set_row(rows, 4U, "RELEASE", values[4], true);
        set_row(rows, 5U, "MAKEUP", values[5], true);
        return 6U;
    case RESONA_ENGINE_NAM:
        if (n < 4U) return 0U;
        format_db_tenths(values[0], ((int)p[0] - 50) * 2);
        format_knob_tenths(values[1], p[1]);
        format_knob_tenths(values[2], p[2]);
        format_knob_tenths(values[3], p[3]);
        set_row(rows, 0U, "LEVEL", values[0], true);
        set_row(rows, 1U, "BASS", values[1], true);
        set_row(rows, 2U, "MID", values[2], true);
        set_row(rows, 3U, "TREBLE", values[3], true);
        return 4U;
    case RESONA_ENGINE_CAB:
        if (n < 3U) return 0U;
        format_ir_cut_frequency(values[0], 0U, p[0]);
        format_ir_cut_frequency(values[1], 1U, p[1]);
        format_db_tenths(values[2], cab_level_tenths(e));
        set_row(rows, 0U, "LOW CUT", values[0], true);
        set_row(rows, 1U, "HIGH CUT", values[1], true);
        set_row(rows, 2U, "LEVEL", values[2], true);
        return 3U;
    default:
        return 0U;
    }
}

/* Settings CPU/MEM snapshot (one row, "99% 99%"). Captured once,
 * when the Settings screen is opened (see primary_action), and reused for
 * every redraw while it stays open: never polled from frame() or a timer. The
 * capture is a single read-only program_resources() call that copies live
 * platform counters — no allocation and no waiting — so its cost is one
 * bounded native call per Settings visit. CPU is the rolling DSP mean
 * (reserved_ticks, falling back to the last block) against the DSP budget
 * (budget_ticks, falling back to the block period): 100% is the budget limit,
 * as in Creator Lab's chain status. The memory percentage is the fullest of the fast-RAM,
 * PSRAM and instruction-memory heaps, the one that limits adding effects. A
 * value the platform does not report (the desktop preview reports neither)
 * shows as "--". Only the two percentages and their valid flags are cached;
 * format_setting_values() renders them without any platform call. */
static uint32_t g_cpu_pct;
static uint32_t g_mem_pct;
static bool g_cpu_pct_valid;
static bool g_mem_pct_valid;

static bool resource_percent(uint32_t used, uint32_t total, uint32_t *out)
{
    float pct;

    if (total == 0U || !out) {
        return false;
    }
    pct = 100.0f * (float)used / (float)total + 0.5f;
    *out = pct >= 999.0f ? 999U : (uint32_t)pct;
    return true;
}

static void format_snapshot_percent(char out[16], bool valid, uint32_t pct)
{
    if (valid) {
        snprintf(out, 16, "%u%%", (unsigned)pct);
    } else {
        snprintf(out, 16, "--");
    }
}

static void capture_resources_snapshot(void)
{
    resona_program_resources r;
    uint32_t totals[3];
    uint32_t frees[3];
    uint32_t cpu_ticks;
    uint32_t cpu_total;
    uint32_t pct;
    uint8_t i;

    g_cpu_pct_valid = false;
    g_mem_pct_valid = false;
    if (!P || !P->program_resources) {
        return;
    }
    memset(&r, 0, sizeof(r));
    P->program_resources(&r);
    cpu_ticks = r.reserved_ticks ? r.reserved_ticks : r.audio_last_ticks;
    cpu_total = r.budget_ticks ? r.budget_ticks : r.period_ticks;
    g_cpu_pct_valid = resource_percent(cpu_ticks, cpu_total, &g_cpu_pct);
    totals[0] = r.fast_total;
    totals[1] = r.psram_total;
    totals[2] = r.code_total;
    frees[0] = r.fast_free;
    frees[1] = r.psram_free;
    frees[2] = r.code_used <= r.code_total ? r.code_total - r.code_used : 0U;
    for (i = 0U; i < 3U; ++i) {
        uint32_t free_bytes = frees[i] <= totals[i] ? frees[i] : totals[i];

        if (resource_percent(totals[i] - free_bytes, totals[i], &pct) &&
            (!g_mem_pct_valid || pct > g_mem_pct)) {
            g_mem_pct = pct;
            g_mem_pct_valid = true;
        }
    }
}

/* CPU-max determination lives entirely on the device (the editor only
 * reads the recorded result via GET_CPU): every successful add/remove —
 * Box UI or web editor — records the CPU just before the change, then
 * polls once more 1s later (TIMER_CPU). For an add, a drop of more than
 * 10 points versus the before value means the guard bypassed an effect
 * (adding should raise CPU, never drop it): cpu_max is set (and the Box
 * toasts CPU Maxed, replacing EFFECT ADDED). The after value becomes the
 * last recorded CPU readers see; cpu_max clears on the next recorded
 * add/remove and whenever a new preset becomes active. A second add
 * within the second overwrites the before value and restarts the timer. */
static uint32_t g_cpu_last_pct;
static bool g_cpu_last_valid;
static uint32_t g_cpu_before_pct;
static bool g_cpu_before_valid;
static bool g_cpu_pending_is_add;
static bool g_cpu_max;

static void cpu_state_reset(void)
{
    g_cpu_last_valid = false;
    g_cpu_before_valid = false;
    g_cpu_max = false;
    (void)P->timer_stop(TIMER_CPU);
}

/* Snapshot the current CPU as the "before" value for an imminent add. */
static void cpu_capture_before(void)
{
    capture_resources_snapshot();
    g_cpu_before_pct = g_cpu_pct;
    g_cpu_before_valid = g_cpu_pct_valid;
}

/* One-shot, 1s after an add/remove: record the settled CPU. Adds also
 * evaluate the drop versus the before value captured at add time. */
static void cpu_check_after_op(void)
{
    capture_resources_snapshot();
    if (!g_cpu_pct_valid) {
        return;
    }
    if (g_cpu_pending_is_add) {
        g_cpu_max = g_cpu_before_valid && g_cpu_before_pct > g_cpu_pct + 10U;
        if (g_cpu_max) {
            show_toast("CPU Maxed");
        }
    } else {
        g_cpu_max = false;
    }
    g_cpu_last_pct = g_cpu_pct;
    g_cpu_last_valid = true;
}

static void format_setting_values(char values[BOX_UI_MAX_ROWS][16])
{
    int32_t v = 0;
    char cpu_text[16];
    char mem_text[16];

    P->setting_get(RESONA_SETTING_LOOPBACK, &v);
    snprintf(values[SETTING_LOOPBACK], 16, "%s", v ? "ON" : "OFF");
    P->setting_get(RESONA_SETTING_INPUT_GAIN, &v);
    snprintf(values[SETTING_INPUT_GAIN], 16, "%+d DB", (int)v);
    snprintf(values[SETTING_GLOBAL_EQ], 16, "OPEN");
    P->setting_get(RESONA_SETTING_USB_VOLUME, &v);
    snprintf(values[SETTING_USB_VOLUME], 16, "%d", (int)v);
    P->setting_get(RESONA_SETTING_BT_ENABLE, &v);
    snprintf(values[SETTING_BLUETOOTH], 16, "%s", v ? "ON" : "OFF");
    P->setting_get(RESONA_SETTING_BT_VOLUME, &v);
    snprintf(values[SETTING_BT_VOLUME], 16, "%d", (int)v);
    if (g_ble_midi_seen && g_ble_midi_last_ch != 0U) {
        snprintf(values[SETTING_BLE_MIDI], 16, "SEEN CH%u",
                 (unsigned)g_ble_midi_last_ch);
    } else {
        snprintf(values[SETTING_BLE_MIDI], 16, "%s",
                 g_ble_midi_seen ? "SEEN" : "NONE");
    }
    P->setting_get(RESONA_SETTING_MIDI_CHANNEL, &v);
    if (v == 0) {
        snprintf(values[SETTING_MIDI_CHANNEL], 16, "OMNI");
    } else {
        snprintf(values[SETTING_MIDI_CHANNEL], 16, "%d", (int)v);
    }
    snprintf(values[SETTING_ENC2_PRESS], 16, "%s", g_action_names[g_gesture_actions[GESTURE_PRESS]]);
    snprintf(values[SETTING_ENC2_LONG], 16, "%s", g_action_names[g_gesture_actions[GESTURE_LONG]]);
    snprintf(values[SETTING_USB_OUT], 16, "%s", g_usb_split ? "WET+DRY" : "WET ONLY");
    snprintf(values[SETTING_MUTE_WET], 16, "%s", g_mute_wet ? "ON" : "OFF");
    snprintf(values[SETTING_SOLO], 16, "SELECT");
    snprintf(values[SETTING_RELOAD], 16, "RELOAD");
    snprintf(values[SETTING_RESTART], 16, "%s", g_restart_confirm ? "RESTART?" : "RESTART");
    snprintf(values[SETTING_MIGRATE], 16, "%s",
             preset_migrate_busy() ? "WORKING" : "MIGRATE");
    snprintf(values[SETTING_FIRMWARE], 16, "%s", g_dev.platform_version);
    snprintf(values[SETTING_BOX_VERSION], 16, "%s", RESONA_APP_VERSION);
    format_snapshot_percent(cpu_text, g_cpu_pct_valid, g_cpu_pct);
    format_snapshot_percent(mem_text, g_mem_pct_valid, g_mem_pct);
    snprintf(values[SETTING_CPU_MEM], 16, "%s %s", cpu_text, mem_text);
}

/* TEMPORARY preset-data migration: the last row is only present while old
 * preset data can still be migrated. Remove with preset_migrate.*. */
static uint8_t settings_row_count(void)
{
    return (uint8_t)(SETTING_COUNT - (preset_migrate_available() ? 0U : 1U));
}

static uint8_t build_settings_rows(box_ui_row_t rows[BOX_UI_MAX_ROWS],
                                   char values[BOX_UI_MAX_ROWS][16])
{
    uint8_t n = 0U;

    format_setting_values(values);
    for (uint8_t i = 0U; i < SETTING_COUNT; ++i) {
        if (i == SETTING_MIGRATE && !preset_migrate_available()) {
            continue;
        }
        set_row(rows, n, g_setting_names[i], values[i],
                i != SETTING_FIRMWARE && i != SETTING_BOX_VERSION &&
                i != SETTING_BLE_MIDI && i != SETTING_CPU_MEM &&
                i != SETTING_SOLO);
        ++n;
    }
    return n;
}

/* ---- App store settings -------------------------------------------------------- */

static void store_save_settings(void)
{
    cs_settings_t st;

    memset(&st, 0, sizeof(st));
    st.active_slot = (uint8_t)(g_preset_slot >= 0 ? g_preset_slot : 0);
    st.bypass = (uint8_t)(g_bypass != 0);
    st.enc2_valid = (uint8_t)(g_enc2_effect_valid != 0);
    st.enc2_fx = g_enc2_effect;
    st.enc2_param = g_enc2_param;
    st.actions[0] = g_gesture_actions[0];
    st.actions[1] = g_gesture_actions[1];
    st.map_valid = (uint8_t)(g_enc2_map_valid != 0);
    st.map_kind = g_enc2_map_kind;
    st.map_row = g_enc2_map_row;
    /* Mute mode is session-only (not persisted): bit1 is always written 0. */
    st.usb_mode = (uint8_t)(g_usb_split ? 0U : 1U);
    st.solo_active = g_solo_cfg_active ? 1U : 0U;
    st.solo_entry = g_solo_cfg_entry;
    st.solo_has_snapshot = g_solo_cfg_has_snapshot ? 1U : 0U;
    (void)cs_save_settings(&st);
}

static void store_load_settings(void)
{
    cs_settings_t st;

    g_gesture_actions[0] = g_default_actions[0];
    g_gesture_actions[1] = g_default_actions[1];
    g_enc2_effect_valid = false;
    g_enc2_effect = 0U;
    g_enc2_param = 0U;
    g_enc2_map_valid = false;
    g_enc2_map_kind = MAP_EFFECT;
    g_enc2_map_row = 0U;
    g_bypass = 0;
    g_preset_slot = 0;
    g_solo_cfg_active = false;
    g_solo_cfg_entry = 0U;
    g_solo_cfg_has_snapshot = false;
    /* Default (also every pre-toggle record, whose byte reads 0): split,
     * wet audible. Bit0 of the stored byte selects stereo. Bit1 (legacy
     * mute-wet flag) is intentionally ignored: MUTE MODE is session-only
     * and always starts OFF after a reboot. */
    g_usb_split = true;
    cg_set_usb_stereo(false);
    g_mute_wet = false;
    cg_set_mute_wet(false);
    if (!cs_load_settings(&st)) {
        return;
    }
    g_usb_split = (st.usb_mode & 1U) == 0U;
    cg_set_usb_stereo(!g_usb_split);
    for (int i = 0; i < GESTURE_COUNT; ++i) {
        if (st.actions[i] < ACTION_COUNT) {
            g_gesture_actions[i] = st.actions[i];
        }
    }
    g_bypass = st.bypass ? 1 : 0;
    if (st.active_slot < cs_slot_count()) {
        g_preset_slot = st.active_slot;
    }
    if (st.enc2_valid && st.enc2_fx < CG_MAX_FX && st.enc2_param < CG_MAX_PARAMS) {
        g_enc2_effect_valid = true;
        g_enc2_effect = st.enc2_fx;
        g_enc2_param = st.enc2_param;
    }
    g_solo_cfg_active = st.solo_active != 0U;
    g_solo_cfg_entry = st.solo_entry;
    g_solo_cfg_has_snapshot = st.solo_has_snapshot != 0U;
    if (st.map_valid && st.map_kind == MAP_GLOBAL_EQ &&
        st.map_row >= 1U && st.map_row <= BOX_UI_GLOBAL_EQ_BANDS + 1U) {
        g_enc2_map_valid = true;
        g_enc2_map_kind = MAP_GLOBAL_EQ;
        g_enc2_map_row = st.map_row;
    }
}

/* The Encoder-2 effect mapping is stored as a chain index; keep it pointing
 * at the same effect across structural edits (and clear it on preset load,
 * where the identity at that index is unknown). */
static void enc2_on_insert(int pos)
{
    if (g_enc2_effect_valid && pos <= (int)g_enc2_effect) {
        ++g_enc2_effect;
        store_save_settings();
    }
}

static void enc2_on_remove(int pos)
{
    if (!g_enc2_effect_valid) {
        return;
    }
    if (pos == (int)g_enc2_effect) {
        g_enc2_effect_valid = false;
    } else if (pos < (int)g_enc2_effect) {
        --g_enc2_effect;
    } else {
        return;
    }
    store_save_settings();
}

static void enc2_on_move(int from, int to)
{
    int e;

    if (!g_enc2_effect_valid) {
        return;
    }
    e = (int)g_enc2_effect;
    if (e == from) {
        g_enc2_effect = (uint8_t)to;
    } else if (from < to && e > from && e <= to) {
        g_enc2_effect = (uint8_t)(e - 1);
    } else if (to < from && e < from && e >= to) {
        g_enc2_effect = (uint8_t)(e + 1);
    } else {
        return;
    }
    store_save_settings();
}

/* ---- presets ------------------------------------------------------------------- */

/* The active slot as parsed by scan_slots() at boot, so app_init does not
 * re-read + re-parse the same record for the initial load. */
static cs_slot_t g_boot_slot;
static bool g_boot_slot_valid;
static int g_boot_slot_index = -1;
/* Shared slot buffer for non-nested slot load/save paths (keeps static
 * RAM bounded: one cs_slot_t instead of one per caller). */
static cs_slot_t g_slot_scratch;

static void scan_slots(void)
{
    memset(g_slot_used, 0, sizeof(g_slot_used));
    memset(g_slot_names, 0, sizeof(g_slot_names));
    g_boot_slot_valid = false;
    g_boot_slot_index = -1;
    for (int i = 0; i < cs_slot_count(); ++i) {
        cs_slot_t *slot = &g_slot_scratch;

        if (cs_load_slot(i, slot)) {
            g_slot_used[i] = true;
            memcpy(g_slot_names[i], slot->name, sizeof(g_slot_names[i]) - 1U);
            g_slot_names[i][16] = '\0';
            if (i == g_preset_slot) {
                memcpy(&g_boot_slot, slot, sizeof(*slot));
                g_boot_slot_valid = true;
                g_boot_slot_index = i;
            }
        }
    }
}

static void preset_blink_stop(void)
{
    g_preset_text_visible = true;
    g_preset_blink_next = 0U;
}

static void preset_saved_show(void)
{
    preset_blink_stop();
    g_preset_saved = true;
    g_preset_saved_until = now() + SAVED_MS;
}

static void preset_name_for(int slot, char *out, size_t cap)
{
    if (!out || cap == 0U) {
        return;
    }
    out[0] = '\0';
    if (slot < 0 || slot >= cs_slot_count()) {
        return;
    }
    /* Preset 1's placeholder: an empty slot 1, or one whose stored name
     * is empty or the legacy auto-stamped "PATCH 1", displays as RBOX.
     * Every other blank name displays as-is (empty). */
    if (slot == 0 && (!g_slot_used[0] || g_slot_names[0][0] == '\0' ||
                      strcmp(g_slot_names[0], "PATCH 1") == 0)) {
        snprintf(out, cap, "RBOX");
        return;
    }
    if (g_slot_used[slot] && g_slot_names[slot][0]) {
        snprintf(out, cap, "%s", g_slot_names[slot]);
    }
}

/* ---- scenes (SCENES-SPEC.md) --------------------------------------------------- */

/* Normalized Q for one live parameter, exactly as stored in slot records. */
static uint16_t fx_q_value(const fx_t *x, uint32_t i)
{
    resona_effect_param q;
    float span;
    float n;

    if (cg_param_info(x, i, &q) != RESONA_OK) {
        return 0U;
    }
    span = q.max - q.min;
    if (span <= 0.0f) {
        return 0U;
    }
    n = (cg_param_value(x, i) - q.min) / span;
    n = n < 0.0f ? 0.0f : (n > 1.0f ? 1.0f : n);
    return (uint16_t)(n * 65535.0f + 0.5f);
}

static void capture_live_arrays(uint8_t enabled[CG_MAX_FX],
                                uint16_t q[CG_MAX_FX][CG_MAX_PARAMS])
{
    memset(enabled, 0, (size_t)CG_MAX_FX);
    memset(q, 0, (size_t)CG_MAX_FX * sizeof(q[0]));
    for (uint8_t e = 0U; e < g_fx_count; ++e) {
        enabled[e] = g_fx[e].enabled;
        for (uint32_t p = 0U; p < g_fx[e].param_count && p < CG_MAX_PARAMS; ++p) {
            q[e][p] = fx_q_value(&g_fx[e], p);
        }
    }
}

static void snapshot_base_from_slot(const cs_slot_t *slot)
{
    memset(g_base_enabled, 0, sizeof(g_base_enabled));
    memset(g_base_q, 0, sizeof(g_base_q));
    g_base_count = slot->count > CG_MAX_FX ? (uint8_t)CG_MAX_FX : slot->count;
    for (uint8_t e = 0U; e < g_base_count; ++e) {
        g_base_enabled[e] = slot->fx[e].enabled;
        memcpy(g_base_q[e], slot->fx[e].q, sizeof(g_base_q[e]));
    }
}

static void snapshot_base_from_live(void)
{
    memset(g_base_enabled, 0, sizeof(g_base_enabled));
    memset(g_base_q, 0, sizeof(g_base_q));
    g_base_count = g_fx_count;
    capture_live_arrays(g_base_enabled, g_base_q);
}

static void scene_fade_cancel(void)
{
    memset(g_fade_mask, 0, sizeof(g_fade_mask));
    g_fade_active = false;
    g_fade_duration_ms = 0U;
}

typedef struct {
    uint16_t fade_speed_ms;
    uint8_t parallel_block; /* 0 = off; 1..7 = earlier block number */
    uint8_t parallel_mix;    /* percent to the earlier block, default 50 */
} preset_settings_cfg_t;

static bool preset_settings_parse(const uint8_t *data, uint32_t len,
                                  preset_settings_cfg_t *out)
{
    uint32_t pos = 0U;

    out->fade_speed_ms = 0U;
    out->parallel_block = 0U;
    out->parallel_mix = 50U;
    if (!data || len == 0U || len > CS_PRESET_SETTINGS_MAX ||
        !cs_preset_settings_valid(data, len)) {
        return false;
    }
    while (pos + 2U <= len) {
        uint8_t id = data[pos];
        uint8_t vl = data[pos + 1U];

        pos += 2U;
        if (pos + vl > len) {
            return false;
        }
        if (id == CS_PRESET_SETTING_SCENE_FADE_SPEED && vl == 2U) {
            uint16_t ms = (uint16_t)data[pos] |
                          (uint16_t)((uint16_t)data[pos + 1U] << 7);

            out->fade_speed_ms = ms <= 3000U ? ms : 0U;
        } else if (id == CS_PRESET_SETTING_PARALLEL && vl == 1U) {
            uint8_t v = data[pos];

            if (v >= 1U && v < CG_MAX_FX) {
                out->parallel_block = v;
            }
        } else if (id == CS_PRESET_SETTING_PARALLEL_MIX && vl == 1U) {
            uint8_t v = data[pos];

            if (v >= 1U && v <= 100U) {
                out->parallel_mix = v;
            }
        }
        pos += vl;
    }
    if (out->parallel_block == 0U) {
        out->parallel_mix = 50U;
    }
    return pos == len;
}

static void preset_settings_load(const uint8_t *data, uint32_t len)
{
    preset_settings_cfg_t cfg;

    if (!preset_settings_parse(data, len, &cfg)) {
        g_preset_settings_len = 0U;
        g_fade_speed_ms = 0U;
        cg_set_parallel(0U, 50U);
        return;
    }
    memcpy(g_preset_settings, data, len);
    g_preset_settings_len = (uint8_t)len;
    g_fade_speed_ms = cfg.fade_speed_ms;
    cg_set_parallel(cfg.parallel_block, cfg.parallel_mix);
}

static void scenes_load_from_slot(const cs_slot_t *slot)
{
    scene_fade_cancel();
    memcpy(g_scene_present, slot->scene_present, sizeof(g_scene_present));
    memcpy(g_scene_enabled, slot->scene_enabled, sizeof(g_scene_enabled));
    memcpy(g_scene_q, slot->scene_q, sizeof(g_scene_q));
}

static void clear_scenes(void)
{
    scene_fade_cancel();
    memset(g_scene_present, 0, sizeof(g_scene_present));
    memset(g_scene_enabled, 0, sizeof(g_scene_enabled));
    memset(g_scene_q, 0, sizeof(g_scene_q));
    g_scene_union_count = 0U;
}

static bool any_scenes_present(void)
{
    for (uint32_t s = 0U; s < CS_SCENE_COUNT; ++s) {
        if (g_scene_present[s]) {
            return true;
        }
    }
    return false;
}

/* Present-scene bitmask for the web editor: bit0=S2, bit1=S3, bit2=S4,
 * bit3=S5 (the on-flash present_mask layout, SCENES-SPEC.md §4.1). */
static uint8_t scene_present_mask(void)
{
    uint8_t mask = 0U;

    for (uint32_t s = 0U; s < CS_SCENE_COUNT; ++s) {
        if (g_scene_present[s]) {
            mask |= (uint8_t)(1U << s);
        }
    }
    return mask;
}

/* Rows on the Scenes screen: DELETE SCENE is only shown on S2–S5 (§3.6). */
static uint8_t scenes_row_count(void)
{
    return g_scene_index > 1U ? (uint8_t)SCENES_ROW_COUNT :
                                (uint8_t)(SCENES_ADD + 1U);
}

static bool scene_is_present(uint8_t no)
{
    if (no == 1U) {
        return true;
    }
    return no >= 2U && no <= SCENE_COUNT && g_scene_present[no - 2U] != 0U;
}

static uint8_t scene_enabled_of(uint8_t no, uint8_t e)
{
    return no <= 1U ? g_base_enabled[e] : g_scene_enabled[no - 2U][e];
}

static uint16_t scene_q_of(uint8_t no, uint8_t e, uint32_t p)
{
    return no <= 1U ? g_base_q[e][p] : g_scene_q[no - 2U][e][p];
}

/* Recompute the fast-apply union table from the retained base + scenes. */
static void recompute_scene_union(void)
{
    uint8_t count = g_base_count < g_fx_count ? g_base_count : g_fx_count;

    g_scene_union_count = 0U;
    for (uint8_t e = 0U; e < count; ++e) {
        scene_union_t *u = &g_scene_union[g_scene_union_count];
        uint32_t pc = g_fx[e].param_count > CG_MAX_PARAMS ? CG_MAX_PARAMS :
                      g_fx[e].param_count;

        u->fx = e;
        u->flags = 0U;
        u->n = 0U;
        for (uint32_t s = 0U; s < CS_SCENE_COUNT; ++s) {
            if (g_scene_present[s] &&
                (g_scene_enabled[s][e] != 0U) != (g_base_enabled[e] != 0U)) {
                u->flags |= 1U;
            }
        }
        for (uint32_t p = 0U; p < pc; ++p) {
            for (uint32_t s = 0U; s < CS_SCENE_COUNT; ++s) {
                if (g_scene_present[s] && g_scene_q[s][e][p] != g_base_q[e][p]) {
                    u->idx[u->n++] = (uint8_t)p;
                    break;
                }
            }
        }
        if ((u->flags & 1U) != 0U || u->n != 0U) {
            ++g_scene_union_count;
        }
    }
}

/* Next present scene (S1 always present) stepping from `current`. */
static uint8_t scene_step(uint8_t current, int delta)
{
    uint8_t list[SCENE_COUNT];
    int n = 0;
    int pos = 0;
    int np;

    list[n++] = 1U;
    for (uint32_t s = 0U; s < CS_SCENE_COUNT; ++s) {
        if (g_scene_present[s]) {
            list[n++] = (uint8_t)(s + 2U);
        }
    }
    for (int i = 0; i < n; ++i) {
        if (list[i] == current) {
            pos = i;
            break;
        }
    }
    np = ((pos + delta) % n + n) % n;
    return list[np];
}

/* Single pass over the live chain: does live match scene `no` exactly, and
 * (when the capture arrays are non-NULL) snapshot live enabled+Q for rollback
 * in the same pass. Replaces the former matches-check + separate capture
 * scan pair in apply_scene_internal. */
static bool live_matches_scene_capture(uint8_t no,
                                       uint8_t cap_enabled[CG_MAX_FX],
                                       uint16_t cap_q[CG_MAX_FX][CG_MAX_PARAMS])
{
    bool matches = true;

    for (uint8_t e = 0U; e < g_fx_count; ++e) {
        uint32_t pc = g_fx[e].param_count > CG_MAX_PARAMS ? CG_MAX_PARAMS :
                      g_fx[e].param_count;

        if (cap_enabled) {
            cap_enabled[e] = g_fx[e].enabled;
        }
        if ((g_fx[e].enabled != 0U) != (scene_enabled_of(no, e) != 0U)) {
            matches = false;
        }
        for (uint32_t p = 0U; p < pc; ++p) {
            uint16_t qv = fx_q_value(&g_fx[e], p);

            if (cap_q) {
                cap_q[e][p] = qv;
            }
            if (qv != scene_q_of(no, e, p)) {
                matches = false;
            }
        }
    }
    return matches;
}

static void set_fx_param_q(uint8_t e, uint32_t p, uint16_t qv)
{
    fx_t *x = &g_fx[e];
    resona_effect_param q;
    float span;

    if (cg_param_info(x, p, &q) != RESONA_OK) {
        return;
    }
    span = q.max - q.min;
    if (span <= 0.0f) {
        return;
    }
    (void)cg_param_set_value(x, p, q.min + ((float)qv / 65535.0f) * span);
}

static void scene_fade_finish(void)
{
    uint8_t scene = g_scene_index;

    if (!g_fade_active) {
        return;
    }
    for (uint8_t e = 0U; e < g_fx_count; ++e) {
        uint16_t mask = g_fade_mask[e];
        uint32_t pc = g_fx[e].param_count > CG_MAX_PARAMS ? CG_MAX_PARAMS :
                      g_fx[e].param_count;

        for (uint32_t p = 0U; p < pc; ++p) {
            if ((mask & (uint16_t)(1U << p)) != 0U) {
                set_fx_param_q(e, p, scene_q_of(scene, e, p));
            }
        }
    }
    scene_fade_cancel();
}

/* Changing SCENE_FADE_SPEED while a fade is running retimes it: keep the
 * current progress fraction and stretch/compress the rest to the new speed. */
static void scene_fade_retime(void)
{
    uint32_t t;
    uint32_t elapsed;
    uint32_t duration;
    uint32_t new_elapsed;

    if (!g_fade_active) {
        return;
    }
    if (g_fade_speed_ms == 0U) {
        scene_fade_finish();
        return;
    }
    t = now();
    duration = g_fade_duration_ms;
    if (duration == 0U) {
        g_fade_duration_ms = g_fade_speed_ms;
        g_fade_start_ms = t;
        return;
    }
    elapsed = t - g_fade_start_ms;
    if (elapsed >= duration) {
        scene_fade_finish();
        return;
    }
    new_elapsed = elapsed * (uint32_t)g_fade_speed_ms / duration;
    g_fade_start_ms = t - new_elapsed;
    g_fade_duration_ms = g_fade_speed_ms;
}

static void scene_fade_step(uint32_t t)
{
    uint32_t elapsed;
    uint32_t duration;

    if (!g_fade_active) {
        return;
    }
    if (g_fade_speed_ms == 0U) {
        scene_fade_finish();
        return;
    }
    elapsed = t - g_fade_start_ms;
    duration = g_fade_duration_ms;
    if (duration == 0U || elapsed >= duration) {
        scene_fade_finish();
        return;
    }
    for (uint8_t e = 0U; e < g_fx_count; ++e) {
        uint16_t mask = g_fade_mask[e];
        uint32_t pc = g_fx[e].param_count > CG_MAX_PARAMS ? CG_MAX_PARAMS :
                      g_fx[e].param_count;

        for (uint32_t p = 0U; p < pc; ++p) {
            if ((mask & (uint16_t)(1U << p)) == 0U) {
                continue;
            }
            {
                int32_t start = (int32_t)g_fade_start_q[e][p];
                int32_t target = (int32_t)scene_q_of(g_scene_index, e, p);
                int32_t cur = start + ((target - start) * (int32_t)elapsed) /
                                       (int32_t)duration;

                if (cur < 0) {
                    cur = 0;
                } else if (cur > 65535) {
                    cur = 65535;
                }
                set_fx_param_q(e, p, (uint16_t)cur);
            }
        }
    }
}

/* Apply only the enabled flags of scene `no` (graph rebuild when any flag
 * changes); used by the SCENE_FADE_SPEED path so parameters can ramp after the
 * commit succeeds. */
static bool apply_scene_enabled(uint8_t no)
{
    bool enabled_changed = false;

    for (uint8_t e = 0U; e < g_fx_count; ++e) {
        uint8_t en = scene_enabled_of(no, e) ? 1U : 0U;

        if ((g_fx[e].enabled != 0U) != (en != 0U)) {
            g_fx[e].enabled = en;
            enabled_changed = true;
        }
    }
    if (enabled_changed) {
        return cg_rebuild(g_bypass != 0) == RESONA_OK;
    }
    return true;
}

/* Apply a scene: full restore when unsaved tweaks must be discarded,
 * otherwise blind union writes only (the fast path, §3.3).
 * Returns false when the graph commit was refused (enabled flags may
 * already be flipped in RAM; the caller rolls back). */
static bool apply_scene_values(uint8_t no, bool full)
{
    bool enabled_changed = false;

    if (full) {
        for (uint8_t e = 0U; e < g_fx_count; ++e) {
            uint8_t en = scene_enabled_of(no, e) ? 1U : 0U;

            if ((g_fx[e].enabled != 0U) != (en != 0U)) {
                g_fx[e].enabled = en;
                enabled_changed = true;
            }
            for (uint32_t p = 0U; p < g_fx[e].param_count &&
                                 p < CG_MAX_PARAMS; ++p) {
                set_fx_param_q(e, p, scene_q_of(no, e, p));
            }
        }
    } else {
        for (uint8_t u = 0U; u < g_scene_union_count; ++u) {
            const scene_union_t *un = &g_scene_union[u];
            uint8_t e = un->fx;

            if (e >= g_fx_count) {
                continue;
            }
            if ((un->flags & 1U) != 0U) {
                uint8_t en = scene_enabled_of(no, e) ? 1U : 0U;

                if ((g_fx[e].enabled != 0U) != (en != 0U)) {
                    g_fx[e].enabled = en;
                    enabled_changed = true;
                }
            }
            for (uint32_t j = 0U; j < un->n; ++j) {
                set_fx_param_q(e, un->idx[j], scene_q_of(no, e, un->idx[j]));
            }
        }
    }
    if (enabled_changed) {
        return cg_rebuild(g_bypass != 0) == RESONA_OK;
    }
    return true;
}

static void apply_scene_internal(uint8_t no)
{
    bool full;
    bool use_fade;
    uint8_t prev_enabled[CG_MAX_FX];
    uint16_t prev_q[CG_MAX_FX][CG_MAX_PARAMS];

    model_pending_flush(); /* structural edit first; may clear scenes */
    if (!scene_is_present(no)) {
        return;
    }
    use_fade = g_fade_speed_ms > 0U && any_scenes_present();
    {
        /* One scan decides same-scene no-op and full-vs-union, capturing
         * rollback values in the same pass — but only when some enabled
         * flag will change: apply_scene_values can only fail via the graph
         * commit that an enabled change triggers, so a param-only switch
         * needs no rollback snapshot at all. */
        bool will_rebuild = false;
        bool matches_active;
        uint8_t e;

        for (e = 0U; e < g_fx_count; ++e) {
            if ((g_fx[e].enabled != 0U) != (scene_enabled_of(no, e) != 0U)) {
                will_rebuild = true;
                break;
            }
        }
        matches_active = live_matches_scene_capture(g_scene_index,
                                                    will_rebuild ? prev_enabled : NULL,
                                                    will_rebuild ? prev_q : NULL);
        if (!g_fade_active && no == g_scene_index && matches_active) {
            g_scene_target = no;
            g_dirty = true;
            return;
        }
        full = !matches_active;
    }
    if (use_fade) {
        if (!apply_scene_enabled(no)) {
            /* Graph refused: restore the previous scene's live values and
             * keep the old scene active. */
            for (uint8_t e = 0U; e < g_fx_count; ++e) {
                g_fx[e].enabled = prev_enabled[e];
                for (uint32_t p = 0U; p < g_fx[e].param_count &&
                                     p < CG_MAX_PARAMS; ++p) {
                    set_fx_param_q(e, p, prev_q[e][p]);
                }
            }
            (void)cg_rebuild(g_bypass != 0);
            g_scene_target = g_scene_index;
            show_toast("SCENE FAILED");
            g_dirty = true;
            return;
        }
        /* A switch starts from the live values; drop any in-flight fade so
         * its intermediate values become the start of the new transition. */
        scene_fade_cancel();
        g_scene_index = no;
        g_scene_target = no;
        {
            bool any = false;

            for (uint8_t e = 0U; e < g_fx_count; ++e) {
                uint16_t mask = 0U;
                uint32_t pc = g_fx[e].param_count > CG_MAX_PARAMS ?
                              CG_MAX_PARAMS : g_fx[e].param_count;

                for (uint32_t p = 0U; p < pc; ++p) {
                    uint16_t cur = fx_q_value(&g_fx[e], p);
                    uint16_t target = scene_q_of(no, e, p);

                    if (cur != target) {
                        g_fade_start_q[e][p] = cur;
                        mask |= (uint16_t)(1U << p);
                        any = true;
                    }
                }
                g_fade_mask[e] = mask;
            }
            if (any) {
                g_fade_active = true;
                g_fade_start_ms = now();
                g_fade_duration_ms = g_fade_speed_ms;
            }
        }
    } else {
        scene_fade_cancel();
        if (!apply_scene_values(no, full)) {
            /* Graph refused: restore the previous scene's live values and
             * keep the old scene active. */
            for (uint8_t e = 0U; e < g_fx_count; ++e) {
                g_fx[e].enabled = prev_enabled[e];
                for (uint32_t p = 0U; p < g_fx[e].param_count &&
                                     p < CG_MAX_PARAMS; ++p) {
                    set_fx_param_q(e, p, prev_q[e][p]);
                }
            }
            (void)cg_rebuild(g_bypass != 0);
            g_scene_target = g_scene_index;
            show_toast("SCENE FAILED");
            g_dirty = true;
            return;
        }
        g_scene_index = no;
        g_scene_target = no;
    }
    if (g_view == BOX_VIEW_SCENES &&
        g_scenes_selected >= scenes_row_count()) {
        g_scenes_selected = SCENES_ADD; /* DELETE row just disappeared */
    }
    if (g_selected_main_item == MAIN_EFFECT0 + g_fx_count && no != 1U) {
        g_selected_main_item = MAIN_SCENE; /* ADD tile just disappeared */
    }
    g_reorder_mode = false;
    /* Scene-table edits, a bypass change, or an unsaved empty slot
     * still leave the preset dirty after the switch. */
    g_preset_dirty = g_tables_dirty || g_bypass != g_stored_bypass ||
                     (g_preset_slot >= 0 && g_preset_slot < cs_slot_count() &&
                      !g_slot_used[g_preset_slot]);
    g_dirty = true;
}

/* User-initiated scene switch (§3.4): unsaved live tweaks are
 * discarded (apply_scene_internal full-restores the target scene when
 * the live values diverge from the active scene) and nothing is
 * written to flash — persisting tweaks is SAVE's job alone. Unsaved
 * scene-table changes stay dirty in RAM until SAVE. A refused graph
 * commit rolls back to the previous scene/tweaks inside
 * apply_scene_internal. */
static void apply_scene(uint8_t no)
{
    if (!scene_is_present(no)) {
        return;
    }
    apply_scene_internal(no);
}

/* Chain lock (§3.5): structural edits are refused while any optional
 * scene exists — an active S2–S5, or any present scene (saved or just
 * created, even before SAVE) while S1 is active. The lock lifts as
 * soon as the last optional scene is deleted. */
static bool chain_locked_by_scenes(void)
{
    return any_scenes_present();
}

/* Chain-lock feedback (§3.5): tell the user how to unlock the chain. */
static void show_scene_lock_toast(void)
{
    show_toast("DELETE ALL SCENES TO EDIT THE CHAIN");
}

/* Safety net if a structural edit ever slips past the chain lock:
 * positional scene data is invalidated, so drop S2–S5 and resync the
 * base snapshot to the live chain. */
static void scenes_on_structural_edit(void)
{
    bool had = any_scenes_present();

    clear_scenes();
    g_scene_browse = false;
    g_scene_index = 1U;
    g_scene_target = 1U;
    snapshot_base_from_live();
    if (had) {
        show_toast("SCENES CLEARED");
    }
}

static void slot_from_chain(cs_slot_t *slot, int index)
{
    memset(slot, 0, sizeof(*slot));
    if (g_preset_settings_len != 0U) {
        memcpy(slot->settings, g_preset_settings, g_preset_settings_len);
        slot->settings_len = g_preset_settings_len;
    }
    slot->version = CS_RECORD_VERSION;
    slot->count = g_fx_count;
    slot->bypass = (uint8_t)(g_bypass != 0);
    if (g_slot_used[index] && g_slot_names[index][0]) {
        memcpy(slot->name, g_slot_names[index], sizeof(slot->name));
    }
    /* Otherwise the name stays blank (memset above): a first save stores
     * an empty name, displayed as-is (preset 1 shows its RBOX placeholder).
     * Names saved by older builds ("PATCH n") are preserved above. */
    for (uint8_t e = 0U; e < g_fx_count; ++e) {
        fx_t *x = &g_fx[e];
        cs_fx_record_t *r = &slot->fx[e];

        r->kind = x->kind;
        r->engine = x->engine;
        r->variant = x->variant;
        r->enabled = x->enabled;
        r->model = x->model;
        r->param_count = x->param_count;
        r->pack_crc32 = x->pack_crc32;
        strncpy(r->pack_id, x->pack_id, CG_PACK_ID_BYTES);
        r->pack_id[CG_PACK_ID_BYTES] = '\0';
        if (x->handle == 0U && x->missing_q_count != 0U) {
            /* Missing placeholder: persist its retained Q values verbatim
             * (no handle, so no metadata to convert floats with). */
            r->param_count = x->missing_q_count;
            memcpy(r->q, x->missing_q, (size_t)x->missing_q_count * sizeof(r->q[0]));
        } else {
            for (uint32_t i = 0U; i < x->param_count && i < CG_MAX_PARAMS; ++i) {
                r->q[i] = fx_q_value(x, i);
            }
        }
    }
}

static int save_current_preset(bool force, bool quiet)
{
    cs_slot_t *slot = &g_slot_scratch;
    int index = g_preset_slot;
    int rc;

    scene_fade_finish(); /* never persist a mid-fade parameter value */
    model_pending_flush(); /* a scrolled-but-unapplied model must be saved */
    if (index < 0 || index >= cs_slot_count()) {
        show_toast("NO PRESET SLOT");
        return -1;
    }
    if (g_slot_used[index] && g_preset_dirty && !g_preset_conflict && !force) {
        g_preset_conflict = true;
        g_preset_text_visible = true;
        g_dirty = true;
        return -1;
    }
    if (g_scene_index != 1U) {
        /* Saving from a scene: its logical values become the live ones,
         * while the base written below stays the retained S1 snapshot. */
        capture_live_arrays(g_scene_enabled[g_scene_index - 2U],
                            g_scene_q[g_scene_index - 2U]);
    }
    slot_from_chain(slot, index);
    if (g_scene_index != 1U) {
        for (uint8_t e = 0U; e < slot->count && e < g_base_count; ++e) {
            slot->fx[e].enabled = g_base_enabled[e];
            for (uint32_t p = 0U; p < slot->fx[e].param_count &&
                                 p < CG_MAX_PARAMS; ++p) {
                slot->fx[e].q[p] = g_base_q[e][p];
            }
        }
    }
    memcpy(slot->scene_present, g_scene_present, sizeof(slot->scene_present));
    memcpy(slot->scene_enabled, g_scene_enabled, sizeof(slot->scene_enabled));
    memcpy(slot->scene_q, g_scene_q, sizeof(slot->scene_q));
    rc = cs_save_slot(index, slot);
    if (rc != RESONA_OK) {
        show_toast(rc == RESONA_ERR_FULL ? "STORAGE FULL" : "SAVE FAILED");
        g_preset_conflict = false;
        g_preset_save_as = false;
        return -1;
    }
    preset_migrate_note_new_preset_saved(); /* TEMPORARY migration hook */
    g_slot_used[index] = true;
    memcpy(g_slot_names[index], slot->name, sizeof(g_slot_names[index]) - 1U);
    g_slot_names[index][16] = '\0';
    snapshot_base_from_slot(slot);
    recompute_scene_union();
    g_tables_dirty = false;
    g_stored_bypass = g_bypass;
    g_preset_dirty = false;
    g_preset_conflict = false;
    g_preset_save = false;
    g_preset_save_as = false;
    if (!quiet) {
        preset_saved_show();
        show_toast("PRESET SAVED");
    }
    store_save_settings();
    return 0;
}

static void add_missing_pack(fx_t *item, const cs_fx_record_t *r)
{
    memset(item, 0, sizeof(*item));
    /* Keep the stored identity: a failed factory engine stays a factory tile (not
     * removable), a failed pack stays a removable MISSING RPK placeholder. */
    item->kind = r->kind == FX_KIND_FACTORY ? FX_KIND_FACTORY : FX_KIND_PACK;
    item->engine = r->engine;
    item->variant = r->variant;
    item->model = r->model;
    item->enabled = r->enabled;
    item->missing = 1U;
    item->handle = 0U;
    item->param_count = 0U;
    item->missing_q_count = r->param_count > CG_MAX_PARAMS ?
                            (uint8_t)CG_MAX_PARAMS : r->param_count;
    memcpy(item->missing_q, r->q, (size_t)item->missing_q_count * sizeof(r->q[0]));
    strncpy(item->pack_id, r->pack_id, CG_PACK_ID_BYTES);
    item->pack_id[CG_PACK_ID_BYTES] = '\0';
    item->pack_crc32 = r->pack_crc32;
    strncpy(item->name, "MISSING RPK", sizeof(item->name) - 1U);
}

/* Dequantize + apply stored Q values to fx. With skip_unchanged, parameters
 * whose current Q already equals the stored Q are not re-set (the diff-load
 * path reusing a live instance). */
static void fx_apply_q(fx_t *fx, const uint16_t *q, uint32_t n, bool skip_unchanged)
{
    uint32_t m = n;
    uint32_t i;

    if (!fx || fx->handle == 0U || !q) {
        return;
    }
    if (m > CG_MAX_PARAMS) {
        m = CG_MAX_PARAMS;
    }
    if (m > fx->param_count) {
        m = fx->param_count;
    }
    for (i = 0U; i < m; ++i) {
        resona_effect_param qi;
        float span;

        if (skip_unchanged && fx_q_value(fx, i) == q[i]) {
            continue;
        }
        if (cg_param_info(fx, i, &qi) != RESONA_OK) {
            continue;
        }
        span = qi.max - qi.min;
        if (span <= 0.0f) {
            continue;
        }
        (void)cg_param_set_value(fx, i, qi.min + ((float)q[i] / 65535.0f) * span);
    }
}

/* Identity match between a live instance (pre-load copy) and a stored record:
 * same kind/engine/variant (factory) or pack id+crc (pack). A stored AUTO
 * model matches any firmware-resolved concrete model on the live instance. */
static bool fx_matches_record(const fx_t *fx, const cs_fx_record_t *r)
{
    if (!fx || fx->handle == 0U || !r) {
        return false;
    }
    if (r->kind == FX_KIND_FACTORY) {
        return fx->kind == FX_KIND_FACTORY && fx->engine == r->engine &&
               fx->variant == r->variant &&
               (r->model == CG_PACK_AUTO_MODEL || fx->model == r->model);
    }
    return fx->kind == FX_KIND_PACK && fx->pack_crc32 == r->pack_crc32 &&
           strcmp(fx->pack_id, r->pack_id) == 0;
}

enum {
    DIFF_OK = 0,       /* new chain committed */
    DIFF_ROLLBACK = 1, /* commit refused; previous chain restored + rebuilt */
    DIFF_RECREATE = 2, /* restore rebuild also refused; caller recreates saved */
    DIFF_FALLBACK = 3  /* create refused for memory; caller uses legacy path */
};

/* Diff-apply a slot onto the live chain: instances whose identity matches a
 * stored record are reused in place (only changed parameters are re-set, like
 * a scene switch); replacements are created BEFORE the old graph is touched
 * and old instances are destroyed only after the new graph commits, so the
 * previous chain keeps playing throughout. On a memory refusal while creating
 * replacements (old + new coexist), staged instances are destroyed and the
 * caller falls back to the legacy destroy-first path. g_bypass must already
 * hold the slot's bypass; saved[] holds the pre-load chain (structs + Q). */
static int apply_slot_diff(const cs_slot_t *slot, fx_t *saved,
                           uint8_t saved_count, int saved_bypass,
                           uint8_t parallel_block, uint8_t parallel_mix)
{
    static fx_t next[CG_MAX_FX]; /* hoisted: two fx arrays + locals are a lot of stack */
    bool claimed[CG_MAX_FX];
    bool reused[CG_MAX_FX];
    int8_t reuse_src[CG_MAX_FX];
    uint16_t reuse_q[CG_MAX_FX][CG_MAX_PARAMS];
    uint8_t reuse_qcount[CG_MAX_FX];
    uint8_t staged = 0U;
    bool need_rebuild = (g_bypass != saved_bypass) ||
        cg_parallel_block() != parallel_block ||
        cg_parallel_mix() != parallel_mix;
    uint8_t e;

    if (slot->count > CG_MAX_FX) {
        return DIFF_FALLBACK;
    }
    memset(claimed, 0, sizeof(claimed));
    memset(reused, 0, sizeof(reused));
    memset(reuse_qcount, 0, sizeof(reuse_qcount));
    for (e = 0U; e < CG_MAX_FX; ++e) {
        reuse_src[e] = -1;
    }
    for (e = 0U; e < slot->count; ++e) {
        const cs_fx_record_t *r = &slot->fx[e];
        int src = -1;
        uint8_t j;

        for (j = 0U; j < saved_count; ++j) {
            if (!claimed[j] && fx_matches_record(&saved[j], r)) {
                src = (int)j;
                break;
            }
        }
        if (src >= 0) {
            uint32_t p;
            uint32_t n = saved[src].param_count < CG_MAX_PARAMS ?
                         saved[src].param_count : CG_MAX_PARAMS;

            claimed[src] = true;
            reused[e] = true;
            reuse_src[e] = (int8_t)src;
            next[e] = saved[src];
            for (p = 0U; p < n; ++p) {
                reuse_q[e][p] = fx_q_value(&next[e], p);
            }
            reuse_qcount[e] = (uint8_t)n;
            if (next[e].enabled != r->enabled) {
                need_rebuild = true;
            }
            next[e].enabled = r->enabled;
            fx_apply_q(&next[e], r->q, r->param_count, true);
        } else {
            fx_t item;
            int rc;

            if (r->kind == FX_KIND_FACTORY) {
                uint32_t model = r->model == CG_PACK_AUTO_MODEL ?
                                 RESONA_EFFECT_AUTO_MODEL : r->model;
                rc = cg_create_factory(&item, r->engine, model, r->variant);
            } else {
                rc = cg_create_pack(&item, r->pack_id, r->pack_crc32);
                if (rc == RESONA_ERR_PACK_CRC) {
                    int retry = cg_create_pack(&item, r->pack_id, 0U);

                    if (retry == RESONA_OK) {
                        show_toast("PACK UPDATED");
                        rc = RESONA_OK;
                    }
                }
            }
            if (rc == RESONA_ERR_NO_MEMORY || rc == RESONA_ERR_BUDGET ||
                rc == RESONA_ERR_FULL) {
                uint8_t k;

                for (k = 0U; k < staged; ++k) {
                    if (!reused[k]) {
                        (void)cg_destroy_item(&next[k]);
                    }
                }
                return DIFF_FALLBACK;
            }
            if (rc != RESONA_OK) {
                add_missing_pack(&item, r);
            } else {
                item.enabled = r->enabled;
                fx_apply_q(&item, r->q, r->param_count, false);
            }
            next[e] = item;
            need_rebuild = true;
        }
        staged++;
    }
    if (slot->count != saved_count) {
        need_rebuild = true;
    } else {
        for (e = 0U; e < slot->count; ++e) {
            if (next[e].handle != saved[e].handle) {
                need_rebuild = true;
                break;
            }
        }
    }
    memcpy(g_fx, next, sizeof(g_fx));
    g_fx_count = slot->count;
    if (need_rebuild &&
        cg_rebuild_parallel(g_bypass != 0, parallel_block, parallel_mix) != RESONA_OK) {
        uint8_t k;

        /* Refused commit: the previous graph is still routed. Restore any
         * reused instance's parameters, drop the staged replacements
         * (unrouted), and put the previous chain back. */
        for (k = 0U; k < staged; ++k) {
            if (reused[k]) {
                fx_t tmp = saved[reuse_src[k]];

                fx_apply_q(&tmp, reuse_q[k], reuse_qcount[k], false);
            } else {
                (void)cg_destroy_item(&next[k]);
            }
        }
        memcpy(g_fx, saved, sizeof(g_fx));
        g_fx_count = saved_count;
        g_bypass = saved_bypass;
        if (cg_rebuild(g_bypass != 0) != RESONA_OK) {
            return DIFF_RECREATE;
        }
        return DIFF_ROLLBACK;
    }
    /* Committed (or routing unchanged): unclaimed old instances are unrouted
     * now and can be destroyed. */
    for (e = 0U; e < saved_count; ++e) {
        if (!claimed[e]) {
            (void)cg_destroy_item(&saved[e]);
        }
    }
    return DIFF_OK;
}

static int recreate_saved_chain(fx_t *saved, uint8_t count); /* below */

static bool apply_slot(const cs_slot_t *slot, int index)
{
    fx_t saved[CG_MAX_FX];
    uint8_t saved_count = g_fx_count;
    int saved_bypass = g_bypass;
    preset_settings_cfg_t cfg;
    int rc_build;
    uint32_t t0 = now();
    char line[64];

    model_pending_cancel(); /* the load supersedes any unapplied model scroll */
    (void)preset_settings_parse(slot->settings, slot->settings_len, &cfg);
    memcpy(saved, g_fx, sizeof(saved));
    /* Capture Q while the handles are alive, for the rollback below
     * (recreate_saved_chain's own prefill would find them destroyed). */
    for (uint8_t i = 0U; i < saved_count; ++i) {
        if (saved[i].handle != 0U) {
            uint32_t n = saved[i].param_count < CG_MAX_PARAMS ?
                         saved[i].param_count : CG_MAX_PARAMS;

            saved[i].missing_q_count = (uint8_t)n;
            for (uint32_t p = 0U; p < n; ++p) {
                saved[i].missing_q[p] = fx_q_value(&saved[i], p);
            }
        }
    }
    g_bypass = slot->bypass ? 1 : 0;
    g_enc2_effect_valid = false; /* identity at any index is unknown now */
    {
        int drc = apply_slot_diff(slot, saved, saved_count, saved_bypass,
                                  cfg.parallel_block, cfg.parallel_mix);

        if (drc == DIFF_ROLLBACK) {
            show_toast("LOAD FAILED");
            snprintf(line, sizeof(line), "rbox95: load slot %d rebuild-failed %lums",
                     index, (unsigned long)(now() - t0));
            P->log(line);
            return false;
        }
        if (drc == DIFF_RECREATE) {
            show_toast("LOAD FAILED");
            (void)recreate_saved_chain(saved, saved_count);
            snprintf(line, sizeof(line), "rbox95: load slot %d rebuild-failed %lums",
                     index, (unsigned long)(now() - t0));
            P->log(line);
            return false;
        }
        if (drc == DIFF_FALLBACK) {
            /* Create-first ran out of instance memory: destroy-first below. */
        }
        /* DIFF_OK falls through to the shared success tail. */
        if (drc != DIFF_FALLBACK) {
            goto slot_applied;
        }
    }
    if (cg_clear_chain() != RESONA_OK) {
        g_bypass = saved_bypass;
        show_toast("LOAD FAILED");
        snprintf(line, sizeof(line), "rbox95: load slot %d dry-failed %lums",
                 index, (unsigned long)(now() - t0));
        P->log(line);
        return false;
    }
    for (uint8_t e = 0U; e < slot->count; ++e) {
        const cs_fx_record_t *r = &slot->fx[e];
        fx_t item;
        int rc;

        if (r->kind == FX_KIND_FACTORY) {
            uint32_t model = r->model == CG_PACK_AUTO_MODEL ?
                             RESONA_EFFECT_AUTO_MODEL : r->model;
            rc = cg_create_factory(&item, r->engine, model, r->variant);
        } else {
            rc = cg_create_pack(&item, r->pack_id, r->pack_crc32);
            if (rc == RESONA_ERR_PACK_CRC) {
                int retry = cg_create_pack(&item, r->pack_id, 0U);

                if (retry == RESONA_OK) {
                    show_toast("PACK UPDATED");
                    rc = RESONA_OK;
                }
            }
        }
        if (rc != RESONA_OK) {
            add_missing_pack(&item, r);
        } else {
            item.enabled = r->enabled;
            for (uint32_t i = 0U; i < r->param_count && i < CG_MAX_PARAMS; ++i) {
                resona_effect_param q;
                float span;

                if (cg_param_info(&item, i, &q) != RESONA_OK) {
                    continue;
                }
                span = q.max - q.min;
                if (span <= 0.0f) {
                    continue;
                }
                (void)cg_param_set_value(&item, i,
                                         q.min + ((float)r->q[i] / 65535.0f) * span);
            }
        }
        if (cg_insert_item(&item, g_fx_count) != RESONA_OK) {
            cg_destroy_item(&item);
        }
    }
    rc_build = cg_rebuild_parallel(g_bypass != 0, cfg.parallel_block, cfg.parallel_mix);
    if (rc_build != RESONA_OK) {
        /* The platform refused the new graph: put the previous chain
         * back (fresh instances) rather than show a preset that is
         * silently dry. */
        show_toast("LOAD FAILED");
        g_bypass = saved_bypass;
        (void)recreate_saved_chain(saved, saved_count);
        snprintf(line, sizeof(line), "rbox95: load slot %d rebuild-failed %lums",
                 index, (unsigned long)(now() - t0));
        P->log(line);
        return false;
    }
slot_applied:
    cpu_state_reset();
    g_preset_slot = index;
    g_preset_target = index;
    g_preset_dirty = false;
    g_tables_dirty = false;
    g_stored_bypass = slot->bypass ? 1 : 0;
    g_preset_conflict = false;
    g_preset_save = false;
    g_preset_save_as = false;
    g_preset_browse = false;
    g_scene_browse = false;
    g_scene_index = 1U;
    g_scene_target = 1U;
    g_reorder_mode = false;
    g_editing = false;
    g_editor_focus = BOX_EDITOR_FOCUS_BLOCK;
    g_selected_row = 0U;
    g_editor_page = 0U;
    g_model_edit = -1;
    g_restart_confirm = false;
    g_view = BOX_VIEW_MAIN;
    snapshot_base_from_slot(slot);
    preset_settings_load(slot->settings, slot->settings_len);
    scenes_load_from_slot(slot);
    recompute_scene_union();
    g_selected_effect = 0U;
    g_selected_main_item = MAIN_PRESET;
    preset_blink_stop();
    snprintf(line, sizeof(line), "rbox95: load slot %d fx=%u %lums",
             index, (unsigned)slot->count, (unsigned long)(now() - t0));
    P->log(line);
    return true;
}

static bool load_slot(int index)
{
    cs_slot_t *slot = &g_slot_scratch;

    /* A direct load (MIDI/WX/confirm/immediate step) supersedes any coalesced
     * pending step. */
    g_step_pending = false;
    (void)P->timer_stop(TIMER_STEP);
    if (index < 0 || index >= cs_slot_count() || !cs_load_slot(index, slot)) {
        return false;
    }
    /* Reloading the active slot while clean (no unsaved tweaks, on the base
     * scene, matching bypass, no missing placeholders, no external-change
     * conflict): the live chain already is this slot, so skip the rebuild
     * entirely. A dirty chain still reloads (discarding tweaks) below. */
    if (index == g_preset_slot && !g_preset_dirty && !g_tables_dirty &&
        !g_preset_conflict && !g_fade_active && g_scene_index == 1U &&
        g_fx_count == slot->count && g_bypass == g_stored_bypass &&
        (slot->bypass ? 1 : 0) == g_stored_bypass) {
        bool missing = false;
        uint8_t i;

        for (i = 0U; i < g_fx_count; ++i) {
            if (g_fx[i].handle == 0U) {
                missing = true;
                break;
            }
        }
        if (!missing) {
            char line[48];

            snprintf(line, sizeof(line), "rbox95: load slot %d unchanged, skipped",
                     index);
            P->log(line);
            g_preset_target = index;
            g_dirty = true;
            return true;
        }
    }
    if (!apply_slot(slot, index)) {
        return false;
    }
    store_save_settings();
    return true;
}

/* Make an empty slot the active one, keeping the current chain as its
 * (unsaved) content: this is what lets every slot be edited and saved,
 * not just the first populated one. */
static bool activate_empty_slot(int index)
{
    static char label[24];
    uint8_t was_parallel_block = cg_parallel_block();
    uint8_t was_parallel_mix = cg_parallel_mix();

    if (index < 0 || index >= cs_slot_count() || g_slot_used[index]) {
        return false;
    }
    scene_fade_finish(); /* don't bake a mid-fade value into the new slot */
    cpu_state_reset();
    g_preset_slot = index;
    g_preset_target = index;
    g_preset_dirty = true;
    g_tables_dirty = false;
    g_stored_bypass = g_bypass;
    g_preset_conflict = false;
    g_preset_save_as = false;
    g_preset_browse = false;
    g_scene_browse = false;
    g_scene_index = 1U;
    g_scene_target = 1U;
    clear_scenes();
    preset_settings_load(NULL, 0U);
    if (cg_parallel_block() != was_parallel_block ||
        cg_parallel_mix() != was_parallel_mix) {
        if (cg_rebuild(g_bypass != 0) != RESONA_OK) {
            /* Keep the indicators on the graph that is still playing. */
            cg_set_parallel(was_parallel_block, was_parallel_mix);
            P->log("rbox95: empty-slot rebuild failed");
        }
    }
    snapshot_base_from_live();
    preset_blink_stop();
    store_save_settings();
    snprintf(label, sizeof(label), "SLOT %d READY", index + 1);
    show_toast(label);
    g_dirty = true;
    return true;
}

static void move_preset_target(int delta)
{
    int next;

    if (delta == 0 || cs_slot_count() == 0) {
        return;
    }
    next = clamp_int((g_preset_target < 0 ? 0 : g_preset_target) + delta,
                     0, cs_slot_count() - 1);
    if (next != g_preset_target) {
        g_preset_target = next;
        g_preset_conflict = false;
        g_dirty = true;
    }
}

static void begin_preset_browse(void)
{
    g_preset_save = false;
    g_preset_conflict = false;
    g_preset_save_as = false;
    g_scene_browse = false;
    g_reorder_mode = false;
    g_editing = false;
    g_preset_target = g_preset_slot >= 0 ? g_preset_slot : 0;
    g_preset_browse = true;
    preset_blink_stop();
}

/* Save As (long-press on the SAVE header tile): the SAVE tile shows the target
 * slot number instead of "SAVE"; Encoder 1 turn changes it, click saves there. */
static void begin_save_as(void)
{
    if (cs_slot_count() == 0) {
        return;
    }
    g_preset_browse = false;
    g_scene_browse = false;
    g_preset_conflict = false;
    g_reorder_mode = false;
    g_editing = false;
    g_preset_target = g_preset_slot >= 0 ? g_preset_slot : 0;
    g_preset_save_as = true;
    preset_blink_stop();
    g_dirty = true;
}

static void confirm_save_as(void)
{
    int target = g_preset_target;

    g_preset_save_as = false;
    if (target < 0 || target >= cs_slot_count()) {
        return;
    }
    g_preset_slot = target;
    (void)save_current_preset(true, false);
}

static void step_preset(int delta)
{
    int next;
    uint32_t ms;

    if (delta == 0 || cs_slot_count() == 0) {
        return;
    }
    /* A successful load lands on the main page (apply_slot resets the
     * view); a refused/empty step must not yank the user out of the
     * page they are on. The first detent of a burst loads immediately;
     * detents arriving within STEP_DEBOUNCE_MS of the previous step are
     * coalesced and loaded once the knob rests (TIMER_STEP), so spinning
     * Enc2 through presets does not recreate a chain per detent. */
    ms = now();
    if (g_step_pending || (uint32_t)(ms - g_last_step_ms) < STEP_DEBOUNCE_MS) {
        int base = g_step_pending ? g_step_target : g_preset_slot;

        next = clamp_int(base + (delta > 0 ? 1 : -1), 0, cs_slot_count() - 1);
        if (next == g_preset_slot) {
            return;
        }
        g_step_pending = true;
        g_step_target = next;
        g_last_step_ms = ms;
        (void)P->timer_start(TIMER_STEP, STEP_DEBOUNCE_MS, 1U);
        return;
    }
    g_last_step_ms = ms;
    next = clamp_int(g_preset_slot + (delta > 0 ? 1 : -1), 0, cs_slot_count() - 1);
    if (next != g_preset_slot) {
        if (!load_slot(next)) {
            show_toast("EMPTY SLOT");
        }
    }
}

/* ---- packs --------------------------------------------------------------------- */

/* A stored name as a player reads it: "02_velvet_comb.rpk" -> "velvet comb". */
static void picker_name(char *out, size_t cap, const char *name)
{
    const char *s = name, *end;
    size_t n = 0U;

    while (*s >= '0' && *s <= '9') ++s;
    if (s != name && (*s == '_' || *s == '-' || *s == ' ')) ++s; else s = name;
    end = s + strlen(s);
    for (const char *d = end; d > s; --d) {
        if (d[-1] == '.') { end = d - 1; break; }
    }
    if (end == s) { s = name; end = name + strlen(name); }
    for (; s < end && n + 1U < cap; ++s) out[n++] = *s == '_' ? ' ' : *s;
    out[n] = '\0';
}

static bool same_name(const char *a, const char *b)
{
    for (; *a && *b; ++a, ++b) {
        char x = *a >= 'a' && *a <= 'z' ? (char)(*a - 32) : *a;
        char y = *b >= 'a' && *b <= 'z' ? (char)(*b - 32) : *b;

        if (x != y) {
            return false;
        }
    }
    return *a == *b;
}

static void fallback_pack_id(pack_item_t *it)
{
    /* Firmware older than entry_pack_id: the entry list carries only display
     * names, so resolve through a compiled catalog of the supported pack IDs
     * (Micro Gain, Micro EQ, Micro Delay, Micro Reverb, Micro Room, Micro Chorus,
     * Micro Flanger and Micro Tremolo from the App-owned algorithms/micro-*
     * projects and supported community packs), then accept a raw entry name
     * that is itself a reverse-DNS ID. Anything else stays ID ? until the
     * firmware provides entry_pack_id(). */
    static const struct {
        const char *name;
        const char *id;
    } catalog[] = {
        {"micro gain", "org.tonio.rbox95.fx.gain"}, /* simple gain in algorithms/micro-gain */
        {"micro eq", "org.tonio.rbox95.fx.eq"}, /* five-band EQ in algorithms/micro-eq */
        {"micro delay", "org.tonio.rbox95.fx.delay"}, /* digital delay in algorithms/micro-delay */
        {"micro reverb", "org.tonio.rbox95.fx.reverb"}, /* freeverb in algorithms/micro-reverb */
        {"micro room", "org.tonio.rbox95.fx.room"}, /* Schroeder 24 kHz reverb in algorithms/micro-room */
        {"itg strobo tuner", "org.itg.strobo-tuner-dsp"},
        {"toire-2a", "com.livtra.toire-2a"},
        {"micro centaur", "org.rbox95.centaur"}, /* Micro Centaur in the klon project */
        {"harmonizer dsp", "org.itg.harmonizer-dsp"},
        {"itg aurora delay dsp", "org.itg.aurora-dsp"},
        {"itg chaos freeze", "org.itg.freeze-dsp"},
        {"itg drop dsp", "org.itg.drop-dsp"},
        {"itg feedbacker dsp", "org.itg.feedbacker-dsp"},
        {"itg pitchbender dsp", "org.itg.pitchbender-dsp"},
        {"toire-76", "com.kianamirayi.toire-76-resona"},
        {"toire-tuneboost", "com.livtra.toire-tuneboost"},
        {"vibe lx", "org.vard.vibe-lx"},
        {"vibe mini", "org.vard.vibe-mini"},
        {"multiverb", "org.vard.multiverb"},
        {"itg bombdrop dsp", "org.itg.bombdrop-dsp"},
        {"error", "org.example.error"},
        {"capture amp gain", "com.captureampgain.resona"},
        {"capture tone eq", "org.example.capture-tone-eq"},
        {"microtubes x ultra", "org.example.darkglass"},
        {"psychedelic bass", "org.example.my-effect"},
        {"sitar", "com.gr55.sitar"},
        {"grand organ", "org.example.grand-organ"},
        {"guitar synth", "org.local.guitar-synth"},
        {"rockman", "org.example.rockman"},
        {"my effect", "org.example.my-effect"},
        {"cali76", "org.example.cali76"},
        {"bass eq（para）", "org.example.bass-eq-para"},
        {"reflections", "org.example.reflections"},
        {"bass eq(normal)", "org.example.bass-eq-normal"},
        {"bass eq(heavy)", "org.example.bass-eq-heavy"},
        {"proeq4", "org.example.proeq4"},
        {"bass comp", "org.example.bass-comp"},
        {"bass micro synth", "org.example.bass-micro-synth"},
        {"x bass drive", "org.example.x-bass-drive"},
        {"vowel choir", "org.resona.sound.vowel-choir"},
        {"tuned ring", "org.resona.sound.tuned-ring"},
        {"spiral echo", "org.resona.sound.spiral-echo"},
        {"shard echo", "org.resona.sound.shard-echo"},
        {"grain cloud", "org.resona.sound.grain-cloud"},
        {"dust memory", "org.resona.sound.dust-memory"},
        {"bounce echo", "org.resona.sound.bounce-echo"},
        {"glitch grid", "org.resona.sound.glitch-grid"},
        {"micro chorus", "org.tonio.rbox95.fx.chorus"}, /* detuned copies in algorithms/micro-chorus */
        {"micro flanger", "org.tonio.rbox95.fx.flanger"}, /* swept comb in algorithms/micro-flanger */
        {"micro tremolo", "org.tonio.rbox95.fx.tremolo"}, /* level LFO in algorithms/micro-tremolo */
    };
    char cand[sizeof(it->raw)];
    size_t len;
    bool dotted = false;
    bool id_like = true;

    for (uint8_t i = 0U; i < g_user_catalog_count; ++i) {
        if (same_name(it->raw, g_user_catalog[i].name) ||
            same_name(it->label, g_user_catalog[i].name)) {
            strncpy(it->id, g_user_catalog[i].id, CG_PACK_ID_BYTES);
            it->id[CG_PACK_ID_BYTES] = '\0';
            it->state = PACK_OK;
            return;
        }
    }
    for (size_t i = 0U; i < sizeof(catalog) / sizeof(catalog[0]); ++i) {
        if (same_name(it->raw, catalog[i].name) ||
            same_name(it->label, catalog[i].name)) {
            strncpy(it->id, catalog[i].id, CG_PACK_ID_BYTES);
            it->id[CG_PACK_ID_BYTES] = '\0';
            it->state = PACK_OK;
            return;
        }
    }
    strncpy(cand, it->raw, sizeof(cand) - 1U);
    cand[sizeof(cand) - 1U] = '\0';
    len = strlen(cand);
    if (len > 4U && same_name(cand + len - 4U, ".rpk")) {
        cand[len - 4U] = '\0';
        len -= 4U;
    }
    for (size_t i = 0U; i < len; ++i) {
        char c = cand[i];

        if (c == '.') {
            dotted = true;
        } else if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                     (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            id_like = false;
        }
    }
    if (dotted && id_like && len < sizeof(it->id)) {
        strncpy(it->id, cand, sizeof(it->id) - 1U);
        it->id[sizeof(it->id) - 1U] = '\0';
        it->state = PACK_OK;
        return;
    }
    it->id[0] = '\0';
    it->state = PACK_NO_ID;
}

/* Factory entries are addable only while their engine is not in the chain. */
static void catalog_refresh_factory_states(void)
{
    for (uint8_t i = 0U; i < g_pack_count; ++i) {
        if (g_packs[i].is_factory) {
            g_packs[i].state = factory_in_chain(g_packs[i].engine) ? PACK_PRESENT : PACK_OK;
        }
    }
}

static void load_user_catalog(void)
{
    int n = cs_load_user_catalog(g_user_catalog, (int)CS_USER_CATALOG_MAX);

    g_user_catalog_count = n > 0 ? (uint8_t)n : 0U;
}

/* ---- custom MIDI controls ------------------------------------------------------ */

static uint32_t midi_effect_hash(const char *s)
{
    uint32_t h = 2166136261U;

    if (!s) {
        return 0U;
    }
    while (*s) {
        h ^= (uint8_t)*s++;
        h *= 16777619U;
    }
    return h;
}

static void load_custom_midi(void)
{
    int n = cs_load_midi_map(g_custom_midi, (int)CS_MIDI_MAP_MAX);

    if (n < 0) {
        n = 0;
    }
    if (n > (int)CS_MIDI_MAP_MAX) {
        n = (int)CS_MIDI_MAP_MAX;
    }
    g_custom_midi_count = (uint8_t)n;
}

static void copy_printable(char *dst, uint32_t cap, const char *src)
{
    uint32_t n = 0U;

    if (!dst || cap == 0U) {
        return;
    }
    while (src && src[n] && n + 1U < cap) {
        uint8_t c = (uint8_t)src[n];

        dst[n] = (c >= 0x20U && c < 0x7FU) ? (char)c : ' ';
        ++n;
    }
    dst[n] = '\0';
}

/* Apply the first matching custom control for a CC (list order wins). Matching
 * requires the active preset (0 = all), then finds the first chain instance of
 * the target effect type and parameter. Returns true when a value was applied. */
static bool custom_midi_apply_cc(uint8_t cc, uint8_t midi_value)
{
    scene_fade_finish(); /* user-driven parameter change takes over from a fade */
    for (uint8_t i = 0U; i < g_custom_midi_count; ++i) {
        const cs_midi_map_entry_t *m = &g_custom_midi[i];
        uint8_t preset_no = (uint8_t)(g_preset_slot + 1);

        if (m->cc != cc) {
            continue;
        }
        if (m->preset != 0U && m->preset != preset_no) {
            continue;
        }
        for (uint8_t e = 0U; e < g_fx_count; ++e) {
            fx_t *x = &g_fx[e];
            uint32_t pidx = 0U;
            resona_effect_param q;
            float value;
            bool found = false;

            if (x->handle == 0U) {
                continue;
            }
            if (m->kind == FX_KIND_FACTORY) {
                if (x->kind != FX_KIND_FACTORY || x->engine != m->engine) {
                    continue;
                }
            } else {
                if (x->kind != FX_KIND_PACK ||
                    midi_effect_hash(x->pack_id) != m->effect_hash) {
                    continue;
                }
            }
            if (m->param_index == CS_MIDI_MAP_PARAM_TOGGLE) {
                bool want_on = midi_value != 0U;

                if ((x->enabled != 0U) != want_on) {
                    toggle_effect(e);
                }
                return true;
            }
            if (m->param_index < x->param_count &&
                cg_param_info(x, m->param_index, &q) == RESONA_OK &&
                same_name(q.name, m->param_name)) {
                pidx = m->param_index;
                found = true;
            } else {
                for (uint32_t p = 0U; p < x->param_count && p < CG_MAX_PARAMS; ++p) {
                    if (cg_param_info(x, p, &q) == RESONA_OK &&
                        same_name(q.name, m->param_name)) {
                        pidx = p;
                        found = true;
                        break;
                    }
                }
            }
            if (!found && m->param_index < x->param_count &&
                cg_param_info(x, m->param_index, &q) == RESONA_OK) {
                pidx = m->param_index;
                found = true;
            }
            if (!found) {
                break;
            }
            if (m->mode == 1U) {
                value = (float)midi_value;
            } else {
                float t = (float)midi_value / 127.0f;

                if ((q.flags & RESONA_PARAM_LOG) && q.min > 0.0f) {
                    value = resona_expf(resona_logf(q.min) +
                                        t * (resona_logf(q.max) - resona_logf(q.min)));
                } else {
                    value = q.min + t * (q.max - q.min);
                }
            }
            if (cg_param_set_value(x, pidx, value) == RESONA_OK) {
                g_preset_dirty = true;
                g_dirty = true;
                return true;
            }
            return false;
        }
    }
    return false;
}

static int apply_custom_midi(const cs_midi_map_entry_t *next, int next_count)
{
    int rc = cs_save_midi_map(next, next_count);

    if (rc == RESONA_OK) {
        memcpy(g_custom_midi, next, sizeof(g_custom_midi));
        g_custom_midi_count = (uint8_t)next_count;
        g_dirty = true;
    }
    return rc;
}

static int custom_midi_add(uint32_t cc, uint32_t mode, uint32_t preset,
                           uint32_t fx_idx, uint32_t param_idx)
{
    cs_midi_map_entry_t next[CS_MIDI_MAP_MAX];
    cs_midi_map_entry_t *m;
    fx_t *x;
    resona_effect_param q;
    int rc;

    bool toggle_target = param_idx == CS_MIDI_MAP_PARAM_TOGGLE;

    if (cc >= 128U || (cc >= 20U && cc <= 24U) || mode > 1U ||
        preset > (uint32_t)CS_MAX_SLOTS || fx_idx >= g_fx_count ||
        (!toggle_target && param_idx >= CG_MAX_PARAMS)) {
        return RESONA_ERR_ARG;
    }
    x = &g_fx[fx_idx];
    if (x->handle == 0U) {
        return RESONA_ERR_ARG;
    }
    if (!toggle_target &&
        (param_idx >= x->param_count ||
         cg_param_info(x, param_idx, &q) != RESONA_OK)) {
        return RESONA_ERR_ARG;
    }
    if (g_custom_midi_count >= CS_MIDI_MAP_MAX) {
        return RESONA_ERR_FULL;
    }
    if (x->kind == FX_KIND_FACTORY) {
        if (x->engine < 1U || x->engine > 5U) {
            return RESONA_ERR_ARG;
        }
        if (!toggle_target && mode != 0U) {
            return RESONA_ERR_ARG; /* factory params are normalized only */
        }
    } else if (x->kind == FX_KIND_PACK) {
        if (!toggle_target && mode == 1U &&
            !(q.min >= 0.0f && q.max <= 127.0f)) {
            return RESONA_ERR_ARG; /* Direct only when the real range fits 0..127 */
        }
    } else {
        return RESONA_ERR_ARG;
    }
    memcpy(next, g_custom_midi, sizeof(next));
    m = &next[g_custom_midi_count];
    memset(m, 0, sizeof(*m));
    m->cc = (uint8_t)cc;
    m->mode = (uint8_t)mode;
    m->preset = (uint8_t)preset;
    m->param_index = (uint8_t)param_idx;
    m->kind = x->kind;
    m->engine = x->kind == FX_KIND_FACTORY ? x->engine : 0U;
    m->effect_hash = x->kind == FX_KIND_PACK ? midi_effect_hash(x->pack_id) : 0U;
    copy_printable(m->effect_label, sizeof(m->effect_label), effect_title(fx_idx));
    copy_printable(m->param_name, sizeof(m->param_name),
                   toggle_target ? "Toggle Effect" : q.name);
    if (!m->effect_label[0] || !m->param_name[0]) {
        return RESONA_ERR_ARG;
    }
    rc = apply_custom_midi(next, (int)g_custom_midi_count + 1);
    return rc;
}

static int custom_midi_del(uint32_t idx)
{
    cs_midi_map_entry_t next[CS_MIDI_MAP_MAX];
    int nc = 0;

    if (idx >= g_custom_midi_count) {
        return RESONA_ERR_ARG;
    }
    memset(next, 0, sizeof(next));
    for (uint32_t i = 0U; i < g_custom_midi_count; ++i) {
        if (i != idx) {
            next[nc++] = g_custom_midi[i];
        }
    }
    return apply_custom_midi(next, nc);
}

/* One enumeration pass over the platform entry list filling both the model
 * banks (AMP/NAM/IR) and the pack catalog (replaces the former separate
 * scan_models + pack_catalog_refresh enumerations at boot). */
static void scan_entries(void)
{
    int n = P->entry_count();
    uint8_t first_pack;

    memset(g_model_count, 0, sizeof(g_model_count));
    g_pack_count = 0U;
    /* The five factory engines head the catalog, in chain order, so each can
     * be added from the ADD page like an installed pack. */
    for (uint8_t e = 0U; e < ENGINES; ++e) {
        pack_item_t *it = &g_packs[g_pack_count++];

        memset(it, 0, sizeof(*it));
        it->is_factory = 1U;
        it->engine = (uint8_t)(RESONA_ENGINE_GATE + e);
        it->state = PACK_OK;
        strncpy(it->label, g_engine_titles[e], sizeof(it->label) - 1U);
        it->label[sizeof(it->label) - 1U] = '\0';
    }
    first_pack = g_pack_count;
    for (int i = 0; i < n; ++i) {
        resona_entry_info en;
        pack_item_t *it;
        uint32_t bank;

        if (P->entry_info((uint32_t)i, &en) != RESONA_OK) {
            continue;
        }
        bank = en.kind == RESONA_ENTRY_AMP ? 0U : en.kind == RESONA_ENTRY_NAM ? 1U :
               en.kind == RESONA_ENTRY_IR ? 2U : MODEL_BANKS;
        if (bank < MODEL_BANKS && g_model_count[bank] < MODEL_SLOTS) {
            g_model_ids[bank][g_model_count[bank]] = en.id;
            strncpy(g_model_names[bank][g_model_count[bank]], en.name, 23);
            g_model_names[bank][g_model_count[bank]][23] = '\0';
            g_model_count[bank]++;
        }
        if (en.kind != RESONA_ENTRY_PACK || g_pack_count >= PACK_MAX) {
            continue;
        }
        it = &g_packs[g_pack_count++];
        memset(it, 0, sizeof(*it));
        memcpy(it->raw, en.name, sizeof(it->raw) - 1U);
        it->raw[sizeof(it->raw) - 1U] = '\0';
        it->entry = RESONA_ENTRY(RESONA_ENTRY_PACK, RESONA_ENTRY_INDEX(en.id));
        en.name[sizeof(en.name) - 1U] = '\0';
        if (en.name[0]) {
            picker_name(it->label, sizeof(it->label), en.name);
        }
        if (!it->label[0]) {
            snprintf(it->label, sizeof(it->label), "RPK %u",
                     (unsigned)RESONA_ENTRY_INDEX(en.id));
        }
        if (cg_has_entry_pack_id()) {
            int rc = cg_entry_pack_id(it->entry, it->id, sizeof(it->id));

            it->state = rc == RESONA_OK ? PACK_OK :
                        rc == RESONA_ERR_PACK_FORMAT ? PACK_INVALID : PACK_NO_ID;
        } else {
            fallback_pack_id(it);
        }
    }
    /* Stable alphabetical order for the packs in the picker (the factory
     * block at the head keeps engine order). */
    for (uint8_t i = (uint8_t)(first_pack + 1U); i < g_pack_count; ++i) {
        pack_item_t item = g_packs[i];
        uint8_t j = i;

        while (j > first_pack && strcmp(g_packs[j - 1U].label, item.label) > 0) {
            g_packs[j] = g_packs[j - 1U];
            --j;
        }
        g_packs[j] = item;
    }
    catalog_refresh_factory_states();
    if (g_add_pack >= (int)g_pack_count || g_add_pack < 0 ||
        g_packs[g_add_pack].state != PACK_OK) {
        g_add_pack = -1;
        for (uint8_t i = 0U; i < g_pack_count; ++i) {
            if (g_packs[i].state == PACK_OK) {
                g_add_pack = i;
                break;
            }
        }
    }
    /* The picker may be open across a catalog shrink (packs uninstalled):
     * keep its selection inside the new list or rendering reads past it. */
    if (g_picker_selected >= g_pack_count) {
        g_picker_selected = g_pack_count ? (uint8_t)(g_pack_count - 1U) : 0U;
    }
}

static const char *pack_value_label(const pack_item_t *it)
{
    if (it->is_factory) {
        return it->state == PACK_PRESENT ? "IN CHAIN" : "FACTORY";
    }
    return it->state == PACK_OK ? "RPK" :
           it->state == PACK_INVALID ? "INVALID RPK" : "ID ?";
}

/* ---- ADD page ------------------------------------------------------------------ */

static void open_add_screen(void)
{
    if (chain_locked_by_scenes()) {
        show_scene_lock_toast();
        return; /* ADD tile is hidden outside S1; on S1 it refuses too (§3.5) */
    }
    catalog_refresh_factory_states();
    g_view = BOX_VIEW_ADD;
    g_add_selected = ADD_EFFECT;
    if (g_add_pack < 0) {
        for (uint8_t i = 0U; i < g_pack_count; ++i) {
            if (g_packs[i].state == PACK_OK) {
                g_add_pack = i;
                break;
            }
        }
    }
    g_reorder_mode = false;
    g_editing = false;
    g_dirty = true;
}

static void move_add_selection(int delta)
{
    if (delta == 0) {
        return;
    }
    g_add_selected = step_index_clamped(g_add_selected, delta, ADD_COUNT);
    g_dirty = true;
}

static int add_effect_now(int pos)
{
    const pack_item_t *pack;
    fx_t item;
    int rc;

    if (chain_locked_by_scenes()) {
        show_scene_lock_toast();
        return RESONA_ERR_STATE;
    }
    if (g_fx_count >= CG_MAX_FX) {
        show_toast("CHAIN FULL");
        return RESONA_ERR_FULL;
    }
    if (g_add_pack < 0 || g_add_pack >= (int)g_pack_count) {
        show_toast("NOTHING TO ADD");
        return RESONA_ERR_ARG;
    }
    catalog_refresh_factory_states();
    pack = &g_packs[g_add_pack];
    if (pack->state != PACK_OK) {
        show_toast(pack->state == PACK_PRESENT ? "ALREADY IN CHAIN" :
                   pack->state == PACK_INVALID ? "INVALID PACK" :
                   "Install effect using web manager");
        return RESONA_ERR_ARG;
    }
    cpu_capture_before(); /* settled CPU of the chain before this add */
    if (pack->is_factory) {
        if (factory_in_chain(pack->engine)) {
            show_toast("ALREADY IN CHAIN");
            return RESONA_ERR_ARG;
        }
        rc = cg_create_factory(&item, pack->engine, RESONA_EFFECT_AUTO_MODEL, 0U);
    } else {
        if (g_pack_create_unsupported) {
            show_toast("PREVIEW: PACKS");
            return RESONA_ERR_UNSUPPORTED;
        }
        rc = cg_create_pack(&item, pack->id, 0U);
    }
    if (rc != RESONA_OK) {
        if (rc == RESONA_ERR_UNSUPPORTED && !pack->is_factory) {
            g_pack_create_unsupported = true;
            show_toast("PREVIEW: PACKS");
        } else if (rc == RESONA_ERR_PACK_ID && !pack->is_factory) {
            show_toast("Install effect using web manager");
        } else {
            show_toast(error_label(rc, false));
        }
        g_dirty = true;
        return rc;
    }
    item.enabled = 1U;
    pos = clamp_int(pos, 0, (int)g_fx_count);
    rc = cg_insert_item(&item, (uint8_t)pos);
    if (rc != RESONA_OK) {
        cg_destroy_item(&item);
        show_toast(error_label(rc, false));
        return rc;
    }
    {
        int brc = cg_rebuild(g_bypass != 0);

        if (brc != RESONA_OK) {
            fx_t removed = g_fx[pos];
            bool restored = false;

            (void)cg_remove_at((uint8_t)pos);
            if (cg_rebuild(g_bypass != 0) == RESONA_OK) {
                /* The new graph is committed without the instance; only now may it go. */
                cg_destroy_item(&removed);
                restored = true;
            } else {
                (void)cg_insert_item(&removed, (uint8_t)pos);
                (void)cg_rebuild(g_bypass != 0);
            }
            show_toast("CHAIN REBUILD FAILED");
            /* Propagate the commit's own error (e.g. NO_MEMORY) when the
             * rollback graph stands, so the web editor can name it. */
            return restored ? brc : RESONA_ERR_STATE;
        }
    }
    g_selected_effect = (uint8_t)pos;
    g_selected_main_item = (uint8_t)(MAIN_EFFECT0 + pos);
    g_preset_dirty = true;
    enc2_on_insert(pos);
    scenes_on_structural_edit();
    g_view = BOX_VIEW_MAIN;
    show_toast("EFFECT ADDED");
    /* Record the settled CPU 1s later and evaluate the drop on-device
     * (recent add: the guard needs time to bypass an overloaded effect). */
    g_cpu_pending_is_add = true;
    (void)P->timer_start(TIMER_CPU, 1000U, 1U);
    return RESONA_OK;
}

static void remove_effect_at(int index)
{
    fx_t removed;

    if (chain_locked_by_scenes()) {
        show_scene_lock_toast();
        return;
    }
    if (index < 0 || index >= (int)g_fx_count || !effect_removable((uint8_t)index)) {
        show_toast("NO EFFECT");
        return;
    }
    removed = g_fx[index];
    (void)cg_remove_at((uint8_t)index);
    if (cg_rebuild(g_bypass != 0) != RESONA_OK) {
        (void)cg_insert_item(&removed, (uint8_t)index);
        (void)cg_rebuild(g_bypass != 0);
        show_toast("REMOVE FAILED");
        return;
    }
    cg_destroy_item(&removed);
    if (g_selected_effect >= g_fx_count) {
        g_selected_effect = g_fx_count ? (uint8_t)(g_fx_count - 1U) : 0U;
    }
    g_preset_dirty = true;
    enc2_on_remove(index);
    scenes_on_structural_edit();
    show_toast("EFFECT REMOVED");
    /* Record the settled CPU 1s later (also cleared cpu_max then). */
    g_cpu_pending_is_add = false;
    (void)P->timer_start(TIMER_CPU, 1000U, 1U);
}

/* Destroy and recreate every instance from `saved` with its settings, then
 * rebuild. Recovery path when the CPU guard has tripped (fault-bypassed) an
 * effect: a fresh instance starts untripped. Order, enabled flags and
 * parameters are preserved; anything that fails to come back becomes a
 * missing placeholder. Returns the placeholder count, or -1 if the rebuilt
 * graph was refused. */
static int recreate_saved_chain(fx_t *saved, uint8_t count)
{
    int failed = 0;

    /* Capture Q values while the saved handles are still alive, so a
     * failed recreation can keep them in its placeholder (the original
     * missing placeholders already carry theirs). */
    for (uint8_t i = 0U; i < count; ++i) {
        resona_effect_param q0;

        /* Skip dead handles (apply_slot's rollback path): their Q was
         * captured while alive and must not be zeroed here. */
        if (saved[i].handle != 0U &&
            cg_param_info(&saved[i], 0U, &q0) == RESONA_OK) {
            uint32_t n = saved[i].param_count < CG_MAX_PARAMS ?
                         saved[i].param_count : CG_MAX_PARAMS;

            saved[i].missing_q_count = (uint8_t)n;
            for (uint32_t p = 0U; p < n; ++p) {
                saved[i].missing_q[p] = fx_q_value(&saved[i], p);
            }
        }
    }
    if (cg_clear_chain() != RESONA_OK) {
        return -1; /* live chain untouched (still routed) */
    }
    for (uint8_t i = 0U; i < count; ++i) {
        fx_t item;
        int rc;

        if (saved[i].handle == 0U) {
            /* Was already a placeholder; keep it as it was. */
            (void)cg_insert_item(&saved[i], g_fx_count);
            continue;
        }
        if (saved[i].kind == FX_KIND_FACTORY) {
            uint32_t model = saved[i].model == CG_PACK_AUTO_MODEL ?
                             RESONA_EFFECT_AUTO_MODEL : saved[i].model;

            rc = cg_create_factory(&item, saved[i].engine, model, saved[i].variant);
        } else {
            rc = cg_create_pack(&item, saved[i].pack_id, saved[i].pack_crc32);
            if (rc == RESONA_ERR_PACK_CRC) {
                rc = cg_create_pack(&item, saved[i].pack_id, 0U);
            }
        }
        if (rc != RESONA_OK) {
            cs_fx_record_t rec;

            memset(&rec, 0, sizeof(rec));
            rec.kind = saved[i].kind;
            rec.engine = saved[i].engine;
            rec.variant = saved[i].variant;
            rec.enabled = saved[i].enabled;
            rec.model = saved[i].model;
            rec.param_count = saved[i].missing_q_count;
            memcpy(rec.q, saved[i].missing_q,
                   (size_t)saved[i].missing_q_count * sizeof(rec.q[0]));
            rec.pack_crc32 = saved[i].pack_crc32;
            strncpy(rec.pack_id, saved[i].pack_id, CG_PACK_ID_BYTES);
            add_missing_pack(&item, &rec);
            ++failed;
        } else {
            uint32_t n = saved[i].param_count < item.param_count ?
                         saved[i].param_count : item.param_count;

            item.enabled = saved[i].enabled;
            for (uint32_t p = 0U; p < n; ++p) {
                item.values[p] = saved[i].values[p];
            }
            (void)cg_apply_values(&item);
        }
        (void)cg_insert_item(&item, g_fx_count);
    }
    if (cg_rebuild(g_bypass != 0) != RESONA_OK) {
        return -1;
    }
    return failed;
}

static void reload_all_effects(void)
{
    fx_t saved[CG_MAX_FX];
    uint8_t count = g_fx_count;
    int failed;

    memcpy(saved, g_fx, (size_t)count * sizeof(saved[0]));
    failed = recreate_saved_chain(saved, count);
    if (failed < 0) {
        show_toast("RELOAD FAILED");
    } else {
        show_toast(failed ? "RELOADED WITH ERRORS" : "EFFECTS RELOADED");
    }
    g_dirty = true;
}

/* ---- solo effect ---------------------------------------------------------------
 *
 * Settings > SOLO EFFECT runs one picked effect on its own, with the rest
 * of the chain unloaded. Factory engines run through the App graph in the
 * effect editor (below). RPK packs need their own screen, which the SDK
 * only offers for preset-chain packs — and preset edits are refused while
 * this App owns the graph — so an RPK solo reboots into a preset-chain
 * mode (solo_mode_begin below) where the pack plays as the preset and
 * draws its own screen; Encoder 1 long-press reboots back and reloads
 * the stored preset — no chain snapshot is taken, so unsaved tweaks
 * are discarded across a reboot-solo (SAVE beforehand to keep them).
 * Nothing here costs CPU or memory until invoked. */

static bool g_picker_solo; /* the picker was opened from Settings > SOLO EFFECT */
static fx_t g_solo_saved[CG_MAX_FX];
static uint8_t g_solo_saved_count;

/* Snapshot the live chain, then destroy every instance (freeing CPU, RAM
 * and code). The muted dry graph is committed first so there is no dry
 * blip while the chain comes down. Costs nothing until invoked. */
static bool solo_snapshot_clear(void)
{
    memcpy(g_solo_saved, g_fx, sizeof(g_solo_saved));
    g_solo_saved_count = g_fx_count;
    g_solo_saved_dirty = g_preset_dirty;
    cg_set_mute_wet(true);
    if (cg_clear_chain() != RESONA_OK) {
        cg_set_mute_wet(g_mute_wet);
        return false;
    }
    return true;
}

static void solo_restore_chain(void)
{
    cg_set_mute_wet(g_mute_wet);
    (void)recreate_saved_chain(g_solo_saved, g_solo_saved_count);
    /* Solo edits are discarded with the solo instance: the preset's
     * dirty state is whatever it was when solo was entered. */
    g_preset_dirty = g_solo_saved_dirty;
}

/* Run one picked effect (factory engine or RPK pack) on its own through
 * the normal graph, in the effect editor. Nothing is created until this
 * is invoked, so SOLO EFFECT costs no CPU or memory at rest. */
static void solo_enter(const pack_item_t *it)
{
    char line[96];
    fx_t item;
    int rc;

    model_pending_cancel(); /* solo replaces the whole chain */
    if (!solo_snapshot_clear()) {
        g_view = BOX_VIEW_SETTINGS;
        show_toast("EFFECT FAILED");
        g_dirty = true;
        return;
    }
    if (it->is_factory) {
        rc = cg_create_factory(&item, it->engine, RESONA_EFFECT_AUTO_MODEL, 0U);
    } else {
        rc = cg_create_pack(&item, it->id, 0U);
    }
    if (rc != RESONA_OK || item.handle == 0U ||
        cg_insert_item(&item, 0U) != RESONA_OK) {
        snprintf(line, sizeof(line), "solo: create failed (%d)", rc);
        P->log(line);
        cg_destroy_item(&item);
        solo_restore_chain();
        g_view = BOX_VIEW_SETTINGS;
        show_toast("EFFECT FAILED");
        g_dirty = true;
        return;
    }
    cg_set_mute_wet(g_mute_wet);
    if (cg_rebuild(false) != RESONA_OK) {
        P->log("solo: graph refused");
        cg_clear_chain();
        solo_restore_chain();
        g_view = BOX_VIEW_SETTINGS;
        show_toast("EFFECT FAILED");
        g_dirty = true;
        return;
    }
    g_solo_active = true;
    g_selected_effect = 0U;
    g_editor_focus = item.param_count > 0U ? BOX_EDITOR_FOCUS_PARAMETER :
                                              BOX_EDITOR_FOCUS_STATE;
    g_editor_page = 0U;
    g_selected_row = 0U;
    g_model_edit = -1;
    g_reorder_mode = false;
    g_editing = false;
    g_view = BOX_VIEW_EDITOR;
    snprintf(line, sizeof(line), "solo: %s", item.name[0] ? item.name : it->label);
    P->log(line);
    g_dirty = true;
}

static void solo_exit(void)
{
    g_solo_active = false;
    solo_restore_chain();
    g_selected_effect = 0U;
    g_selected_row = 0U;
    g_editor_focus = BOX_EDITOR_FOCUS_BLOCK;
    g_editor_page = 0U;
    g_model_edit = -1;
    g_reorder_mode = false;
    g_editing = false;
    g_view = BOX_VIEW_SETTINGS;
    P->log("solo: chain restored");
    g_dirty = true;
}

/* ---- reboot-solo (RPK packs: their own screen, factory-style) -------------------
 *
 * Entering: set the persisted solo flag/entry, reboot. app_init then
 * sees the flag and runs solo_mode_begin instead of taking the graph:
 * it makes the picked pack the playing preset with a program_edit job
 * (refused while an App owns the graph, which is why the edit happens
 * here, after the reboot) and the pack draws its own screen. Exiting
 * (Encoder 1 long-press) clears the flag and reboots; the normal init
 * reloads the stored preset (unsaved tweaks discarded — unlike the
 * in-app solo above, nothing preserves the live chain across the
 * reboots, and no snapshot is written to flash). */

/* App-store writes are stepped across timer events (see chain_store.c),
 * so a reboot requested right after saving must wait until the queue
 * drains or the just-written settings are lost. */
static bool g_reboot_after_store;

static void reboot_when_store_idle(void)
{
    if (!cs_store_busy()) {
        P->reboot(); /* does not return on the device */
    }
    g_reboot_after_store = true;
}

static void solo_reboot_exit(void)
{
    g_solo_cfg_active = false;
    store_save_settings();
    P->log("solo: returning to rbox95");
    reboot_when_store_idle(); /* does not return on the device once idle */
}

static void solo_reboot_enter(const pack_item_t *it)
{
    /* No snapshot: returning from the reboot-solo reloads the stored
     * preset and discards whatever was unsaved at entry. Only the
     * persisted solo flag/entry (settings) is written. */
    g_solo_cfg_has_snapshot = false;
    g_solo_cfg_active = true;
    g_solo_cfg_entry = it->entry;
    store_save_settings();
    P->log("solo: rebooting into pack");
    /* The settings write above is queued; rebooting now would lose
     * it, so TIMER_STORE drains the queue first. */
    reboot_when_store_idle(); /* does not return on the device once idle */
}

/* Boot-time solo entry: validate the pack still exists, then set it as
 * the playing preset. Returns false (flag cleared) to fall through to
 * the normal init. */
static bool solo_mode_begin(void)
{
    resona_entry_info ei;
    resona_chain_edit edit;
    int n = P->entry_count();
    bool found = false;

    for (int i = 0; i < n; ++i) {
        memset(&ei, 0, sizeof(ei));
        if (P->entry_info((uint32_t)i, &ei) == RESONA_OK &&
            ei.id == g_solo_cfg_entry &&
            RESONA_ENTRY_KIND(ei.id) == RESONA_ENTRY_PACK) {
            found = true;
            break;
        }
    }
    if (!found) {
        P->log("solo: pack no longer installed");
        g_solo_cfg_active = false;
        store_save_settings();
        return false;
    }
    memset(&edit, 0, sizeof(edit));
    edit.version = 1U;
    edit.size = sizeof(edit);
    edit.op = RESONA_CHAIN_SET;
    edit.source = RESONA_CHAIN_RPK;
    edit.entry = g_solo_cfg_entry;
    if (P->program_edit(&edit) <= 0) {
        P->log("solo: program_edit refused");
        g_solo_cfg_active = false;
        store_save_settings();
        return false;
    }
    g_solo_mode = true;
    g_solo_edit_pending = true;
    g_solo_edit_seen = false;
    g_solo_screen_started = false;
    g_solo_edit_t0 = now();
    P->input_config(RESONA_INPUT_SELECTOR, RESONA_INPUT_DOUBLE);
    P->input_config(RESONA_INPUT_CUSTOMIZE, 0U);
    P->log("solo: preset job started");
    return true;
}

/* One solo-mode frame: poll the preset job until the pack plays, then
 * draw the pack's own screen (the factory App's pattern). */
static void solo_frame(void)
{
    if (g_solo_edit_pending) {
        resona_program_job job;

        memset(&job, 0, sizeof(job));
        job.version = 1U;
        job.size = sizeof(job);
        if (P->program_job(&job) == RESONA_OK) {
            if (job.state >= RESONA_PROGRAM_QUEUED &&
                job.state <= RESONA_PROGRAM_STARTING) {
                g_solo_edit_seen = true;
            } else if (job.id != 0U &&
                       job.state == RESONA_PROGRAM_COMPLETE) {
                g_solo_edit_pending = false;
                P->log("solo: pack playing");
            } else if ((g_solo_edit_seen || job.id != 0U) &&
                       (job.state == RESONA_PROGRAM_FAILED ||
                        job.state == RESONA_PROGRAM_CANCELLED)) {
                P->log("solo: preset job failed");
                solo_reboot_exit();
                return;
            }
        }
        if ((int32_t)(now() - g_solo_edit_t0) > 8000) {
            P->log("solo: preset job timed out");
            solo_reboot_exit();
            return;
        }
        {
            resona_ui *ui = P->screen_begin(&g_fb, &g_stride);

            if (ui) {
                ui->clear(ui->ctx, RESONA_RGB(7, 9, 12));
                ui->text(ui->ctx, 14, 42, 2, RESONA_RGB(232, 227, 211),
                         "STARTING SOLO EFFECT");
                P->screen_present(0, 0, 320, 172);
            }
        }
        return;
    }
    {
        const bool was_started = g_solo_screen_started;
        const int rc = P->program_effect_screen_draw(0U, was_started ? 0U : 1U);

        if (rc >= 0) {
            g_solo_screen_started = true;
            if (!was_started || rc > 0) {
                P->screen_present(0, 0, 0, 0);
            }
        } else {
            resona_ui *ui = P->screen_begin(&g_fb, &g_stride);

            if (ui) {
                ui->clear(ui->ctx, RESONA_RGB(7, 9, 12));
                ui->text(ui->ctx, 14, 42, 2, RESONA_RGB(255, 90, 60),
                         "EFFECT HAS NO SCREEN");
                ui->text(ui->ctx, 14, 87, 1, RESONA_RGB(232, 227, 211),
                         "Long-press Encoder 1 to go back.");
                P->screen_present(0, 0, 320, 172);
            }
            g_solo_screen_started = false;
        }
    }
}

static uint8_t build_add_rows(box_ui_row_t rows[BOX_UI_MAX_ROWS],
                              char values[BOX_UI_MAX_ROWS][16])
{
    const pack_item_t *pack = g_add_pack >= 0 && g_add_pack < (int)g_pack_count ?
                              &g_packs[g_add_pack] : NULL;

    memset(values, 0, BOX_UI_MAX_ROWS * 16U);
    if (g_pack_count == 0U) {
        snprintf(values[ADD_EFFECT], 16, "NOTHING TO ADD");
    } else if (pack && !pack->is_factory && g_pack_create_unsupported) {
        snprintf(values[ADD_EFFECT], 16, "UNAVAILABLE");
    } else if (pack) {
        snprintf(values[ADD_EFFECT], 16, "%s", pack->label[0] ? pack->label : "NONE");
    } else {
        snprintf(values[ADD_EFFECT], 16, "NONE");
    }
    snprintf(values[ADD_ADD], 16, "ADD");
    set_row(rows, ADD_EFFECT, "EFFECT", values[ADD_EFFECT],
            pack && !(pack->is_factory == 0U && g_pack_create_unsupported));
    set_row(rows, ADD_ADD, "ADD EFFECT", values[ADD_ADD],
            pack && pack->state == PACK_OK && g_fx_count < CG_MAX_FX &&
            (pack->is_factory || !g_pack_create_unsupported));
    return ADD_COUNT;
}

/* ---- Scenes page (SCENES-SPEC.md §3.6) ----------------------------------------- */

static uint8_t scenes_next_number(void)
{
    uint8_t next = 2U;

    for (uint32_t s = 0U; s < CS_SCENE_COUNT; ++s) {
        if (g_scene_present[s]) {
            next = (uint8_t)(s + 3U);
        }
    }
    return next;
}

static uint8_t build_scenes_rows(box_ui_row_t rows[BOX_UI_MAX_ROWS],
                                 char values[BOX_UI_MAX_ROWS][16])
{
    uint8_t next = scenes_next_number();

    memset(values, 0, BOX_UI_MAX_ROWS * 16U);
    if (next > SCENE_COUNT) {
        snprintf(values[SCENES_ADD], 16, "FULL");
    } else {
        snprintf(values[SCENES_ADD], 16, "S%u", (unsigned)next);
    }
    set_row(rows, SCENES_ADD, "ADD SCENE", values[SCENES_ADD],
            next <= SCENE_COUNT);
    if (g_scene_index > 1U) {
        snprintf(values[SCENES_DELETE], 16, "S%u", (unsigned)g_scene_index);
        set_row(rows, SCENES_DELETE, "DELETE SCENE", values[SCENES_DELETE],
                true);
    }
    return scenes_row_count();
}

static void open_scenes_screen(void)
{
    g_view = BOX_VIEW_SCENES;
    g_scenes_selected = SCENES_ADD;
    g_editing = false;
    g_scene_browse = false;
    g_dirty = true;
}

static void move_scenes_selection(int delta)
{
    if (delta == 0) {
        return;
    }
    if (g_scenes_selected >= scenes_row_count()) {
        g_scenes_selected = SCENES_ADD;
    }
    g_scenes_selected = step_index_clamped(g_scenes_selected, delta,
                                           scenes_row_count());
    g_dirty = true;
}

/* Append a copy of the current scene (live values) as the new last
 * scene, switch straight to it and return to the main page (§3.6).
 * The switch goes through apply_scene() (§3.4): no auto-save — the
 * copy carries the live tweaks into the new scene in RAM, and the
 * creation stays dirty (g_tables_dirty) until SAVE persists it. */
static void add_scene_now(void)
{
    static char label[24];
    uint8_t next = scenes_next_number();
    uint8_t s;
    scene_fade_finish(); /* copy the target scene, not a mid-fade value */
    if (next > SCENE_COUNT) {
        show_toast("SCENES FULL");
        return;
    }
    s = (uint8_t)(next - 2U);
    capture_live_arrays(g_scene_enabled[s], g_scene_q[s]);
    g_scene_present[s] = 1U;
    recompute_scene_union();
    g_preset_dirty = true;
    g_tables_dirty = true;
    snprintf(label, sizeof(label), "SCENE S%u ADDED", (unsigned)next);
    show_toast(label);
    apply_scene(next);
    g_view = BOX_VIEW_MAIN;
    g_dirty = true;
}

/* Delete the current scene; deleting S2–S5 falls back to S1 and
 * closes the Scenes screen back to the main page (§3.6). */
static void delete_current_scene(void)
{
    static char label[24];
    uint8_t no;

    if (g_scene_index <= 1U) {
        show_toast("CANNOT DELETE S1");
        return;
    }
    no = g_scene_index;
    /* Apply S1 directly (no auto-save: the scene being deleted takes
     * its live tweaks with it) while it is still in the union, so
     * every parameter it had changed is restored (blind-apply invariant). */
    apply_scene_internal(1U);
    g_scene_present[no - 2U] = 0U;
    memset(g_scene_enabled[no - 2U], 0, sizeof(g_scene_enabled[no - 2U]));
    memset(g_scene_q[no - 2U], 0, sizeof(g_scene_q[no - 2U]));
    recompute_scene_union();
    g_preset_dirty = true;
    g_tables_dirty = true;
    snprintf(label, sizeof(label), "SCENE S%u DELETED", (unsigned)no);
    show_toast(label);
    g_view = BOX_VIEW_MAIN;
    g_dirty = true;
}

static void scenes_input(const resona_event *e)
{
    if (e->input != RESONA_INPUT_SELECTOR) {
        return;
    }
    if (e->kind == RESONA_EVENT_TURN) {
        move_scenes_selection(e->value);
    } else if (e->kind == RESONA_EVENT_CLICK) {
        if (g_scenes_selected == SCENES_ADD) {
            add_scene_now();
        } else {
            delete_current_scene();
        }
    } else if (e->kind == RESONA_EVENT_LONG) {
        g_view = BOX_VIEW_MAIN;
        g_dirty = true;
    }
}

/* ---- picker -------------------------------------------------------------------- */

static void picker_open(void)
{
    catalog_refresh_factory_states();
    if (g_pack_count == 0U) {
        show_toast("NOTHING TO ADD");
        return;
    }
    g_picker_solo = false;
    g_picker_selected = g_add_pack >= 0 ? (uint8_t)g_add_pack : 0U;
    g_view = BOX_VIEW_PICKER;
    g_editing = false;
    g_dirty = true;
}

/* Settings > SOLO EFFECT: the same catalog picker, but choosing runs the
 * effect on its own instead of adding it to the chain. */
static void picker_open_solo(void)
{
    catalog_refresh_factory_states();
    if (g_pack_count == 0U) {
        show_toast("NO EFFECTS");
        return;
    }
    g_picker_solo = true;
    g_picker_selected = 0U;
    g_view = BOX_VIEW_PICKER;
    g_editing = false;
    g_dirty = true;
}

static void picker_choose(void)
{
    if (g_picker_solo) {
        const pack_item_t *it;

        g_picker_solo = false;
        if (g_picker_selected >= g_pack_count) {
            g_view = BOX_VIEW_SETTINGS;
            g_dirty = true;
            return;
        }
        it = &g_packs[g_picker_selected];
        if (it->is_factory) {
            solo_enter(it); /* graph solo in the editor (no own screen) */
        } else {
            solo_reboot_enter(it); /* preset solo: the pack draws itself */
        }
        return;
    }
    if (g_picker_selected < g_pack_count) {
        g_add_pack = g_picker_selected;
    }
    g_view = BOX_VIEW_ADD;
    g_dirty = true;
}

static void picker_input(const resona_event *e)
{
    if (e->input != RESONA_INPUT_SELECTOR) {
        return;
    }
    if (e->kind == RESONA_EVENT_TURN) {
        g_picker_selected = step_index_clamped(g_picker_selected, e->value, g_pack_count);
        g_dirty = true;
    } else if (e->kind == RESONA_EVENT_CLICK) {
        picker_choose();
    } else if (e->kind == RESONA_EVENT_LONG) {
        g_view = g_picker_solo ? BOX_VIEW_SETTINGS : BOX_VIEW_ADD;
        g_picker_solo = false;
        g_dirty = true;
    }
}

/* ---- navigation ---------------------------------------------------------------- */

static void show_volume_popup(void)
{
    g_volume_popup_until = now() + POPUP_MS;
}

static void adjust_master_volume(int delta)
{
    if (delta == 0) {
        return;
    }
    if (set_volume(g_volume + delta * 2) == 0) {
        sync_platform();
        show_volume_popup();
    }
}

static void update_tile_window(void)
{
    uint8_t count = main_tile_count();

    if (count <= BOX_UI_VISIBLE_EFFECTS) {
        g_tile_first = 0U;
        return;
    }
    if (g_selected_main_item >= MAIN_EFFECT0) {
        uint8_t sel = (uint8_t)(g_selected_main_item - MAIN_EFFECT0);

        if (sel < g_tile_first) {
            g_tile_first = sel;
        } else if (sel >= g_tile_first + BOX_UI_VISIBLE_EFFECTS) {
            g_tile_first = (uint8_t)(sel - BOX_UI_VISIBLE_EFFECTS + 1U);
        }
    }
    if (g_tile_first > count - BOX_UI_VISIBLE_EFFECTS) {
        g_tile_first = (uint8_t)(count - BOX_UI_VISIBLE_EFFECTS);
    }
}

/* Manual S scroll while the S box is clicked (browsing): steps the
 * *target* through present scenes only; click applies it (§3.2). */
static void move_scene(int delta)
{
    uint8_t next = scene_step(g_scene_target, delta);

    if (next != g_scene_target) {
        g_scene_target = next;
        g_dirty = true;
    }
}

static void move_main(int delta)
{
    if (delta == 0) {
        return;
    }
    if (g_preset_save_as || g_preset_browse) {
        move_preset_target(delta);
        return;
    }
    if (g_scene_browse) {
        move_scene(delta);
        return;
    }
    if (g_reorder_mode) {
        if (g_selected_main_item >= MAIN_EFFECT0 &&
            g_selected_main_item < MAIN_EFFECT0 + g_fx_count) {
            int from = g_selected_main_item - MAIN_EFFECT0;
            int to = clamp_int(from + delta, 0, (int)g_fx_count - 1);

            if (from != to) {
                cg_move_item((uint8_t)from, (uint8_t)to);
                if (cg_rebuild(g_bypass != 0) != RESONA_OK) {
                    cg_move_item((uint8_t)to, (uint8_t)from);
                    (void)cg_rebuild(g_bypass != 0);
                    show_toast("MOVE FAILED");
                } else {
                    g_selected_main_item = (uint8_t)(MAIN_EFFECT0 + to);
                    g_selected_effect = (uint8_t)to;
                    g_preset_dirty = true;
                    enc2_on_move(from, to);
                    scenes_on_structural_edit();
                }
            }
        }
        return;
    }
    if (g_selected_main_item == MAIN_VOLUME && g_editing) {
        adjust_master_volume(delta);
        return;
    }
    g_selected_main_item = step_index_clamped(g_selected_main_item, delta, main_tile_count() + MAIN_EFFECT0);
    g_editing = false;
    g_preset_conflict = false;
    if (g_selected_main_item >= MAIN_EFFECT0 && g_selected_main_item < MAIN_EFFECT0 + g_fx_count) {
        g_selected_effect = (uint8_t)(g_selected_main_item - MAIN_EFFECT0);
    }
    g_dirty = true;
}

static void move_effect(int delta)
{
    uint8_t next;

    if (g_fx_count == 0U || delta == 0) {
        return;
    }
    next = step_index_clamped(g_selected_effect, delta, g_fx_count);
    g_selected_effect = next;
    g_selected_main_item = (uint8_t)(MAIN_EFFECT0 + next);
}

static void model_pending_cancel(void)
{
    g_model_pending = false;
    g_model_pending_model = false;
    g_model_pending_variant = false;
    g_model_edit = -1;
    (void)P->timer_stop(TIMER_MODEL);
}

/* Apply a coalesced model/variant scroll: one cg_recreate for the final
 * target instead of one per detent. Flushed at knob-rest (TIMER_MODEL) and
 * by save/scene-switch/home/editor-confirm/WX paths. */
static void model_pending_flush(void)
{
    uint8_t e;
    bool had_model;
    bool had_variant;
    uint8_t pending_var;
    int idx;
    int bank;
    uint32_t model;
    uint8_t var;
    int rc;

    if (!g_model_pending) {
        return;
    }
    e = g_model_pending_fx;
    had_model = g_model_pending_model;
    had_variant = g_model_pending_variant;
    pending_var = g_model_pending_var;
    idx = g_model_pending_idx;
    g_model_pending = false;
    g_model_pending_model = false;
    g_model_pending_variant = false;
    (void)P->timer_stop(TIMER_MODEL);
    if (e >= g_fx_count || !effect_builtin(e) || g_fx[e].handle == 0U) {
        g_model_edit = -1;
        return;
    }
    bank = model_bank(e);
    if (had_model) {
        if (bank < 0 || idx < 0 || idx >= (int)g_model_count[bank]) {
            g_model_edit = model_browse_origin(e);
            return;
        }
        model = RESONA_ENTRY_INDEX(g_model_ids[bank][idx]);
    } else {
        model = g_fx[e].model == CG_PACK_AUTO_MODEL ?
                RESONA_EFFECT_AUTO_MODEL : g_fx[e].model;
    }
    var = g_fx[e].variant;
    if (had_variant && pending_var < effect_variant_count(e)) {
        var = pending_var;
    }
    rc = cg_recreate(e, model, var, g_bypass != 0);
    if (rc == RESONA_OK) {
        if (had_model) {
            g_model_edit = idx;
        }
        if (!g_solo_active) {
            g_preset_dirty = true;
            scenes_on_structural_edit();
        }
        g_dirty = true;
    } else {
        show_toast(error_label(rc, false));
        if (had_model) {
            g_model_edit = model_browse_origin(e);
        }
    }
}

static void move_model(int delta)
{
    uint8_t e = g_selected_effect;
    int bank = model_bank(e);
    int n = bank >= 0 ? (int)g_model_count[bank] : 0;
    int current;
    int next;

    if (chain_locked_by_scenes() && !g_solo_active) {
        show_scene_lock_toast();
        return;
    }
    if (delta == 0 || n == 0 || !effect_builtin(e)) {
        return;
    }
    current = (g_model_pending && g_model_pending_fx == e &&
               g_model_pending_model) ?
              g_model_pending_idx : model_selected(e);
    next = clamp_int((current < 0 ? (delta > 0 ? -1 : n) : current) + delta, 0, n - 1);
    if (next == current) {
        return;
    }
    if (next == model_selected(e)) {
        /* Scrolled back to the playing model: nothing to recreate. */
        if (g_model_pending && g_model_pending_fx == e) {
            g_model_pending_model = false;
            if (!g_model_pending_variant) {
                g_model_pending = false;
                (void)P->timer_stop(TIMER_MODEL);
            }
        }
        g_model_edit = next;
        g_dirty = true;
        return;
    }
    /* The name scrolls instantly (g_model_edit); the recreate runs once
     * MODEL_DEBOUNCE_MS after the last detent. */
    g_model_pending = true;
    g_model_pending_fx = e;
    g_model_pending_model = true;
    g_model_pending_idx = next;
    g_model_edit = next;
    (void)P->timer_start(TIMER_MODEL, MODEL_DEBOUNCE_MS, 1U);
    g_dirty = true;
}

static void move_subtype(int delta)
{
    uint8_t e = g_selected_effect;
    uint8_t count = effect_variant_count(e);
    uint8_t current;
    uint8_t next;

    if (chain_locked_by_scenes() && !g_solo_active) {
        show_scene_lock_toast();
        return;
    }
    if (delta == 0 || count <= 1U || !effect_builtin(e)) {
        return;
    }
    current = (g_model_pending && g_model_pending_fx == e &&
               g_model_pending_variant) ?
              g_model_pending_var : g_fx[e].variant;
    next = step_index_clamped(current, delta, count);
    if (next == current) {
        return;
    }
    if (next == g_fx[e].variant) {
        /* Scrolled back to the playing variant: nothing to recreate. */
        if (g_model_pending && g_model_pending_fx == e) {
            g_model_pending_variant = false;
            if (!g_model_pending_model) {
                g_model_pending = false;
                (void)P->timer_stop(TIMER_MODEL);
            }
        }
        g_dirty = true;
        return;
    }
    g_model_pending = true;
    g_model_pending_fx = e;
    g_model_pending_variant = true;
    g_model_pending_var = next;
    (void)P->timer_start(TIMER_MODEL, MODEL_DEBOUNCE_MS, 1U);
    g_dirty = true;
}

/* A user pack has no TYPE/model selector row in its editor (it showed only
 * "USER PACK"); its parameters start one row higher, four to a page. */
static uint8_t editor_page_size(uint8_t e)
{
    return effect_is_pack(e) ? 4U : 3U;
}

static uint8_t editor_row_count(void)
{
    fx_t *x;
    uint8_t n;
    uint8_t count = 0U;
    uint8_t i;

    if (effect_builtin(g_selected_effect)) {
        return effect_row_count(g_selected_effect);
    }
    /* Count pack rows without building them (the former full build ran
     * per-row value formatting on every input-path count query): the row
     * list stops at the first parameter whose info cannot be read, exactly
     * as build_editor_rows does. */
    x = effect_at(g_selected_effect);
    if (!x) {
        return 0U;
    }
    n = effect_row_count(g_selected_effect);
    for (i = 0U; i < n; ++i) {
        resona_effect_param info;

        if (cg_param_info(x, i, &info) != RESONA_OK) {
            break;
        }
        count++;
    }
    return count;
}

static bool editor_row_mutable(void)
{
    return g_selected_row < editor_row_count();
}

static void move_editor_focus(int delta)
{
    bool has_model = effect_has_model(g_selected_effect);
    bool has_selector = !effect_is_pack(g_selected_effect);
    uint8_t param_base = has_selector ? 3U : 2U;
    uint8_t item_count = (uint8_t)(param_base + editor_row_count());
    int current;
    uint8_t next;

    if (delta == 0) {
        return;
    }
    if (g_editor_focus == BOX_EDITOR_FOCUS_BLOCK) {
        current = 0;
    } else if (g_editor_focus == BOX_EDITOR_FOCUS_STATE) {
        current = 1;
    } else if (has_selector &&
               (g_editor_focus == BOX_EDITOR_FOCUS_TYPE ||
                (g_editor_focus == BOX_EDITOR_FOCUS_MODEL && has_model))) {
        current = 2;
    } else {
        current = param_base + (int)g_selected_row;
    }
    next = step_index_clamped((uint8_t)current, delta, item_count);
    if (next == 0) {
        g_editor_focus = BOX_EDITOR_FOCUS_BLOCK;
        g_selected_row = 0U;
    } else if (next == 1) {
        g_editor_focus = BOX_EDITOR_FOCUS_STATE;
        g_selected_row = 0U;
    } else if (next == 2 && has_selector) {
        g_editor_focus = has_model ? BOX_EDITOR_FOCUS_MODEL : BOX_EDITOR_FOCUS_TYPE;
        g_selected_row = 0U;
        g_editor_page = 0U;
    } else {
        g_editor_focus = BOX_EDITOR_FOCUS_PARAMETER;
        g_selected_row = (uint8_t)(next - param_base);
        g_editor_page = (uint8_t)(g_selected_row / editor_page_size(g_selected_effect));
    }
    g_dirty = true;
}

static void edit_effect_value(uint8_t e, uint8_t row, int delta)
{
    uint32_t engine = effect_engine(e);
    int value;

    if (delta == 0 || e >= g_fx_count) {
        return;
    }
    scene_fade_finish(); /* manual parameter edit takes over from a fade */
    if (!effect_builtin(e)) {
        if (nudge_effect_param(e, row, delta) && !g_solo_active) {
            g_preset_dirty = true;
        }
        return;
    }
    if (row >= effect_row_count(e)) {
        return;
    }
    if (engine == RESONA_ENGINE_CAB && row == 2U) {
        int steps = (cab_level_tenths(e) + 120 + (delta < 0 ? 4 : 0)) / 5;

        value = clamp_int(steps + delta, 0, 48) * 5 - 120;
        if (param_norm_set(e, row, (float)(value + 120) / 240.0f) == RESONA_OK &&
            !g_solo_active) {
            g_preset_dirty = true;
        }
    } else {
        value = clamp_int((int)param_percent(e, row) + delta, 0, 100);
        if (param_norm_set(e, row, (float)value / 100.0f) == RESONA_OK &&
            !g_solo_active) {
            g_preset_dirty = true;
        }
    }
    g_dirty = true;
}

static void edit_editor_value(int delta)
{
    if (delta == 0 || !editor_row_mutable()) {
        return;
    }
    edit_effect_value(g_selected_effect, g_selected_row, delta);
}

static void edit_editor_selection(int delta)
{
    if (g_editor_focus == BOX_EDITOR_FOCUS_BLOCK) {
        move_effect(delta);
        g_model_edit = model_browse_origin(g_selected_effect);
        g_selected_row = 0U;
        g_editor_page = 0U;
    } else if (g_editor_focus == BOX_EDITOR_FOCUS_STATE) {
        if (delta != 0 && effect_enabled(g_selected_effect) != (delta > 0)) {
            toggle_effect(g_selected_effect);
        }
    } else if (g_editor_focus == BOX_EDITOR_FOCUS_TYPE) {
        move_subtype(delta);
    } else if (g_editor_focus == BOX_EDITOR_FOCUS_MODEL) {
        move_model(delta);
    } else {
        edit_editor_value(delta);
    }
}

static void edit_mapped_value(int delta)
{
    if (delta == 0) {
        return;
    }
    if (eq_mapped()) {
        if (g_enc2_map_row >= 1U && g_enc2_map_row <= BOX_UI_GLOBAL_EQ_BANDS) {
            uint8_t band = (uint8_t)(g_enc2_map_row - 1U);

            g_eq_bands[band] = (int8_t)clamp_int(g_eq_bands[band] + delta, -30, 30);
        } else if (g_enc2_map_row == BOX_UI_GLOBAL_EQ_BANDS + 1U) {
            g_eq_level = (int8_t)clamp_int(g_eq_level + delta, -24, 24);
        }
        eq_apply(true);
        return;
    }
    if (effect_mapped()) {
        edit_effect_value(g_enc2_effect, g_enc2_param, delta);
        return;
    }
    /* Nothing mapped: Encoder 2 turns the master volume. */
    adjust_master_volume(delta);
}

static void move_global_eq(int delta)
{
    if (delta == 0) {
        return;
    }
    if (g_editing) {
        if (g_global_eq_selected >= 1U && g_global_eq_selected <= BOX_UI_GLOBAL_EQ_BANDS) {
            uint8_t band = (uint8_t)(g_global_eq_selected - 1U);

            g_eq_bands[band] = (int8_t)clamp_int(g_eq_bands[band] + delta, -30, 30);
        } else if (g_global_eq_selected == BOX_UI_GLOBAL_EQ_BANDS + 1U) {
            g_eq_level = (int8_t)clamp_int(g_eq_level + delta, -24, 24);
        }
        eq_apply(false);
        return;
    }
    g_global_eq_selected = step_index_clamped(g_global_eq_selected, delta,
                                              BOX_UI_GLOBAL_EQ_BANDS + 2U);
}

static void sync_input_policy(void)
{
    P->input_config(RESONA_INPUT_CUSTOMIZE,
                    (g_view == BOX_VIEW_MAIN && g_gesture_actions[GESTURE_LONG] == ACTION_NONE) ?
                    RESONA_INPUT_PRESS_ON_DOWN : 0U);
    P->input_config(RESONA_INPUT_SELECTOR,
                    (g_preset_browse || g_scene_browse || g_preset_conflict ||
                     g_preset_save_as ||
                     g_view == BOX_VIEW_PICKER || g_view == BOX_VIEW_ADD ||
                     g_view == BOX_VIEW_SCENES) ? 0U :
                    RESONA_INPUT_DOUBLE);
}

static void edit_setting(int delta)
{
    int32_t v = 0;

    if (delta == 0) {
        return;
    }
    switch (g_settings_selected) {
    case SETTING_LOOPBACK:
        P->setting_set(RESONA_SETTING_LOOPBACK, delta > 0);
        break;
    case SETTING_INPUT_GAIN:
        P->setting_get(RESONA_SETTING_INPUT_GAIN, &v);
        P->setting_set(RESONA_SETTING_INPUT_GAIN, clamp_int((int)v + delta, -20, 20));
        break;
    case SETTING_USB_VOLUME:
        P->setting_get(RESONA_SETTING_USB_VOLUME, &v);
        P->setting_set(RESONA_SETTING_USB_VOLUME, clamp_int((int)v + delta, 0, 100));
        break;
    case SETTING_BLUETOOTH:
        P->setting_set(RESONA_SETTING_BT_ENABLE, delta > 0);
        break;
    case SETTING_BT_VOLUME:
        P->setting_get(RESONA_SETTING_BT_VOLUME, &v);
        P->setting_set(RESONA_SETTING_BT_VOLUME, clamp_int((int)v + delta, 0, 100));
        break;
    case SETTING_MIDI_CHANNEL:
        P->setting_get(RESONA_SETTING_MIDI_CHANNEL, &v);
        P->setting_set(RESONA_SETTING_MIDI_CHANNEL, clamp_int((int)v + delta, 0, 16));
        break;
    case SETTING_USB_OUT: {
        /* Clockwise: WET+DRY split on capture ch.2; anticlockwise: wet only (stereo). */
        bool split = delta > 0;

        if (split != g_usb_split) {
            g_usb_split = split;
            cg_set_usb_stereo(!split);
            if (cg_rebuild(g_bypass != 0) != RESONA_OK) {
                /* A failed commit keeps the old graph playing: revert the
                 * flags to match it (the rebuild re-commits that graph). */
                g_usb_split = !split;
                cg_set_usb_stereo(split);
                (void)cg_rebuild(g_bypass != 0);
                show_toast("USB OUT FAILED");
            } else {
                store_save_settings();
            }
        }
        break;
    }
    case SETTING_MUTE_WET: {
        /* Clockwise: wet chain inaudible at the device output (capture and
         * USB monitoring unaffected); anticlockwise: wet audible again. */
        bool mute = delta > 0;

        if (mute != g_mute_wet) {
            g_mute_wet = mute;
            cg_set_mute_wet(mute);
            if (cg_rebuild(g_bypass != 0) != RESONA_OK) {
                g_mute_wet = !mute;
                cg_set_mute_wet(!mute);
                (void)cg_rebuild(g_bypass != 0);
                show_toast("MUTE MODE FAILED");
            }
            /* No store_save_settings(): MUTE MODE is session-only. */
        }
        break;
    }
    case SETTING_ENC2_PRESS:
    case SETTING_ENC2_LONG: {
        uint8_t g = (uint8_t)(g_settings_selected - SETTING_ENC2_PRESS);

        g_gesture_actions[g] = step_index_clamped(g_gesture_actions[g], delta, ACTION_COUNT);
        store_save_settings();
        /* No sync_input_policy() here: the app_event tail re-syncs after
         * every event, including this input event. */
        break;
    }
    default:
        break;
    }
    g_dirty = true;
}

static void open_selected_block(void)
{
    if (g_selected_effect >= g_fx_count) {
        return;
    }
    g_selected_row = 0U;
    g_editor_focus = BOX_EDITOR_FOCUS_BLOCK;
    g_editor_page = 0U;
    g_editing = false;
    g_model_edit = model_browse_origin(g_selected_effect);
    g_view = BOX_VIEW_EDITOR;
}

/* ---- actions ------------------------------------------------------------------- */

static void home_action(void)
{
    model_pending_flush(); /* leaving the editor applies a pending model scroll */
    if (g_view == BOX_VIEW_GLOBAL_EQ) {
        eq_apply(true);
    }
    g_view = BOX_VIEW_MAIN;
    g_editing = false;
    g_reorder_mode = false;
    g_preset_browse = false;
    g_scene_browse = false;
    g_scene_target = g_scene_index;
    g_preset_save = false;
    g_preset_conflict = false;
    g_preset_save_as = false;
    g_preset_target = g_preset_slot;
    g_model_edit = -1;
    g_volume_popup_until = 0U;
    g_restart_confirm = false;
    preset_blink_stop();
    g_dirty = true;
}

static void primary_action(void)
{
    switch (g_view) {
    case BOX_VIEW_MAIN:
        if (g_reorder_mode) {
            g_reorder_mode = false;
            break;
        }
        if (g_preset_save_as) {
            confirm_save_as();
            break;
        }
        if (g_preset_conflict) {
            (void)save_current_preset(true, false);
            break;
        }
        if (g_preset_browse) {
            if (load_slot(g_preset_target)) {
                g_preset_browse = false;
            } else if (!activate_empty_slot(g_preset_target)) {
                show_toast("EMPTY SLOT");
            }
            break;
        }
        if (g_scene_browse) {
            /* Click again to apply the browsed target scene (§3.2). */
            g_scene_browse = false;
            apply_scene(g_scene_target);
            break;
        }
        switch (g_selected_main_item) {
        case MAIN_PRESET:
            begin_preset_browse();
            break;
        case MAIN_SCENE:
            g_scene_browse = true;
            g_scene_target = g_scene_index;
            g_editing = false;
            break;
        case MAIN_GLOBAL:
            g_view = BOX_VIEW_SETTINGS;
            g_editing = false;
            preset_migrate_refresh(); /* TEMPORARY migration hook */
            capture_resources_snapshot(); /* snapshot on entry only; never polled */
            break;
        case MAIN_VOLUME:
            g_editing = !g_editing;
            if (g_editing) {
                show_volume_popup();
            } else {
                g_volume_popup_until = 0U;
            }
            break;
        case MAIN_SAVE:
            (void)save_current_preset(false, false);
            break;
        default:
            if (effect_slot_selected()) {
                open_add_screen();
            } else {
                open_selected_block();
            }
            break;
        }
        break;
    case BOX_VIEW_EDITOR:
        if (g_editing) {
            model_pending_flush(); /* confirm applies a pending model scroll */
        }
        if (g_editor_focus == BOX_EDITOR_FOCUS_BLOCK || g_editor_focus == BOX_EDITOR_FOCUS_STATE) {
            g_editing = !g_editing;
        } else if (g_editor_focus == BOX_EDITOR_FOCUS_TYPE && effect_variant_count(g_selected_effect) > 1U) {
            g_editing = !g_editing;
        } else if (g_editor_focus == BOX_EDITOR_FOCUS_MODEL && effect_has_model(g_selected_effect)) {
            if (!g_editing && g_model_edit < 0) {
                g_model_edit = model_browse_origin(g_selected_effect);
            }
            g_editing = !g_editing;
        } else if (g_editor_focus == BOX_EDITOR_FOCUS_PARAMETER && editor_row_mutable()) {
            g_editing = !g_editing;
        }
        break;
    case BOX_VIEW_SETTINGS:
        if (g_settings_selected == SETTING_GLOBAL_EQ) {
            g_view = BOX_VIEW_GLOBAL_EQ;
            g_editing = false;
        } else if (g_settings_selected == SETTING_SOLO) {
            picker_open_solo();
        } else if (g_settings_selected == SETTING_RELOAD) {
            reload_all_effects();
        } else if (g_settings_selected == SETTING_RESTART) {
            if (!g_restart_confirm) {
                g_restart_confirm = true;
            } else {
                store_save_settings();
                reboot_when_store_idle(); /* reboots once the write lands */
                show_toast("REBOOT REQUESTED");
            }
        } else if (g_settings_selected == SETTING_MIGRATE) {
            /* TEMPORARY migration action: convert old slots, then reboot. */
            if (preset_migrate_start()) {
                show_toast("MIGRATING PRESETS");
            }
        } else if (g_settings_selected != SETTING_FIRMWARE &&
                   g_settings_selected != SETTING_BOX_VERSION &&
                   g_settings_selected != SETTING_BLE_MIDI &&
                   g_settings_selected != SETTING_CPU_MEM) {
            g_editing = !g_editing;
        }
        break;
    case BOX_VIEW_GLOBAL_EQ:
        if (g_global_eq_selected == 0U) {
            g_eq_enabled = !g_eq_enabled;
            eq_apply(true);
            g_editing = false;
        } else if (g_editing) {
            eq_apply(true);
            g_editing = false;
        } else {
            g_editing = true;
        }
        break;
    case BOX_VIEW_ADD:
        switch (g_add_selected) {
        case ADD_EFFECT:
            picker_open();
            break;
        case ADD_ADD:
            (void)add_effect_now((int)g_fx_count); /* append at the end */
            break;
        default:
            break;
        }
        g_dirty = true;
        break;
    case BOX_VIEW_PICKER:
        picker_choose();
        break;
    default:
        break;
    }
}

static void save_action(void)
{
    if (g_view == BOX_VIEW_ADD || g_view == BOX_VIEW_PICKER ||
        g_view == BOX_VIEW_SCENES || g_preset_save_as) {
        return;
    }
    (void)save_current_preset(false, false);
}

static void encoder1_long_action(void)
{
    bool on_pedal = g_selected_main_item >= MAIN_EFFECT0 &&
                    g_selected_main_item < MAIN_EFFECT0 + g_fx_count;

    model_pending_flush(); /* long-press exits apply a pending model scroll */
    if (g_view == BOX_VIEW_ADD) {
        g_view = BOX_VIEW_MAIN;
        g_dirty = true;
        return;
    }
    if (g_view == BOX_VIEW_PICKER) {
        g_view = BOX_VIEW_ADD;
        g_dirty = true;
        return;
    }
    if (g_view == BOX_VIEW_SCENES) {
        g_view = BOX_VIEW_MAIN;
        g_dirty = true;
        return;
    }
    if (g_view == BOX_VIEW_MAIN && g_selected_main_item == MAIN_SCENE &&
        !g_preset_browse && !g_preset_conflict && !g_preset_save_as) {
        /* Long-press S box: cancel browsing first, then open Scenes (§3.2/3.6). */
        if (g_scene_browse) {
            g_scene_browse = false;
            g_scene_target = g_scene_index;
            g_dirty = true;
            return;
        }
        open_scenes_screen();
        return;
    }
    if (g_view == BOX_VIEW_MAIN && g_selected_main_item == MAIN_SAVE &&
        !g_preset_browse && !g_preset_conflict && !g_preset_save_as) {
        begin_save_as();
        return;
    }
    if (g_view == BOX_VIEW_MAIN && on_pedal && chain_locked_by_scenes()) {
        show_scene_lock_toast();
        return; /* chain locked by scenes: long-press only explains (§3.5) */
    }
    if (g_view == BOX_VIEW_MAIN && !g_preset_browse && !g_preset_conflict && on_pedal) {
        uint8_t e = (uint8_t)(g_selected_main_item - MAIN_EFFECT0);

        if (!g_reorder_mode) {
            g_reorder_mode = true;
            g_editing = false;
            return;
        }
        /* Already moving pedals: long-press again removes this one. */
        if (effect_removable(e)) {
            remove_effect_at(e); /* Box UI long-press remove */
            g_reorder_mode = false;
            g_selected_main_item = (uint8_t)(MAIN_EFFECT0 +
                                            (e < g_fx_count ? e : g_fx_count));
            g_dirty = true;
        } else {
            show_toast("NO EFFECT");
        }
        return;
    }
    home_action();
}

static bool assign_enc2_from_view(void)
{
    if (g_view == BOX_VIEW_EDITOR && g_editor_focus == BOX_EDITOR_FOCUS_PARAMETER &&
        editor_row_mutable()) {
        g_enc2_effect_valid = true;
        g_enc2_effect = g_selected_effect;
        g_enc2_param = g_selected_row;
        g_enc2_map_valid = false;
        store_save_settings();
        g_dirty = true;
        return true;
    }
    if (g_view == BOX_VIEW_GLOBAL_EQ && g_global_eq_selected >= 1U) {
        g_enc2_effect_valid = false;
        g_enc2_map_valid = true;
        g_enc2_map_kind = MAP_GLOBAL_EQ;
        g_enc2_map_row = g_global_eq_selected;
        store_save_settings();
        g_dirty = true;
        return true;
    }
    return false;
}

static bool current_control_is_enc2_mapped(void)
{
    if (g_view == BOX_VIEW_EDITOR) {
        return g_editor_focus == BOX_EDITOR_FOCUS_PARAMETER &&
               effect_param_mapped(g_selected_effect, g_selected_row);
    }
    if (g_view == BOX_VIEW_GLOBAL_EQ) {
        return eq_mapped() && g_global_eq_selected >= 1U && g_enc2_map_row == g_global_eq_selected;
    }
    return false;
}

static bool clear_enc2_mapping(void)
{
    if (g_view == BOX_VIEW_EDITOR) {
        g_enc2_effect_valid = false;
    } else {
        g_enc2_map_valid = false;
        g_enc2_map_kind = MAP_EFFECT;
        g_enc2_map_row = 0U;
    }
    store_save_settings();
    g_enc2_popup_until = 0U;
    g_dirty = true;
    return true;
}

static void fill_enc2_popup(void)
{
    static const char *const eq_names[BOX_UI_GLOBAL_EQ_BANDS + 1U] = {
        "100", "250", "630", "1.6K", "4K", "LEVEL"
    };
    box_ui_row_t rows[BOX_UI_MAX_ROWS];
    char values[BOX_UI_MAX_ROWS][16];
    uint8_t count;
    uint8_t e;
    uint8_t row;

    memset(g_enc2_popup_title, 0, sizeof(g_enc2_popup_title));
    memset(g_enc2_popup_value, 0, sizeof(g_enc2_popup_value));
    if (eq_mapped()) {
        uint8_t control = g_enc2_map_row;

        if (control < 1U || control > BOX_UI_GLOBAL_EQ_BANDS + 1U) {
            return;
        }
        snprintf(g_enc2_popup_title, sizeof(g_enc2_popup_title), "GLOBAL EQ %s", eq_names[control - 1U]);
        format_eq_steps(g_enc2_popup_value,
                        control <= BOX_UI_GLOBAL_EQ_BANDS ? g_eq_bands[control - 1U] : g_eq_level);
        return;
    }
    if (!effect_mapped()) {
        return;
    }
    e = g_enc2_effect;
    row = g_enc2_param;
    memset(rows, 0, sizeof(rows));
    count = build_editor_rows(e, rows, values);
    if (row >= count) {
        return;
    }
    snprintf(g_enc2_popup_title, sizeof(g_enc2_popup_title), "%s %s", effect_title(e), rows[row].label);
    snprintf(g_enc2_popup_value, sizeof(g_enc2_popup_value), "%s", rows[row].value);
}

static void toggle_engine(uint32_t engine)
{
    for (uint8_t e = 0U; e < g_fx_count; ++e) {
        if (effect_engine(e) == engine) {
            toggle_effect(e);
            return;
        }
    }
}

/* Encoder-2 SCENE action (§3.9, decision I): cancel any pending browse
 * mode without applying it, then advance from the active scene to the
 * next present one, applying it immediately. */
/* Cancel every pending browse mode without applying its target
 * (shared by the Enc2 SCENE action, decision I, and MIDI scene selects). */
static void scene_cancel_pending(void)
{
    g_scene_browse = false;
    g_preset_browse = false;
    g_preset_save_as = false;
    g_preset_conflict = false;
    g_preset_save = false;
    g_preset_target = g_preset_slot;
    g_reorder_mode = false;
    g_scene_target = g_scene_index;
}

static void scene_advance_dir(int delta)
{
    uint8_t next;

    scene_cancel_pending();
    next = scene_step(g_scene_index, delta);
    if (next != g_scene_index) {
        apply_scene(next);
    }
}

static void advance_scene(void)
{
    scene_advance_dir(1);
}

static void perform_action(uint8_t action)
{
    switch (action) {
    case ACTION_PRESET_UP: step_preset(1); break;
    case ACTION_PRESET_DOWN: step_preset(-1); break;
    case ACTION_GATE:
    case ACTION_COMP:
    case ACTION_RESONA:
    case ACTION_NAM:
    case ACTION_CAB: toggle_engine(RESONA_ENGINE_GATE + (uint32_t)(action - ACTION_GATE)); break;
    case ACTION_BYPASS:
        g_bypass = g_bypass ? 0 : 1;
        if (cg_rebuild(g_bypass != 0) != RESONA_OK) {
            g_bypass = g_bypass ? 0 : 1;
            (void)cg_rebuild(g_bypass != 0);
            show_toast("CHAIN REBUILD FAILED");
        } else {
            g_preset_dirty = true;
            store_save_settings();
        }
        g_dirty = true;
        break;
    case ACTION_GLOBAL_EQ:
        g_eq_enabled = !g_eq_enabled;
        eq_apply(true);
        break;
    case ACTION_SCENE:
        advance_scene();
        break;
    case ACTION_CC127:
        /* Trigger the custom MIDI control mapped to CC 127 without sending
         * an actual MIDI message, alternating 127 and 0 on each trigger. */
        g_cc127_value = g_cc127_value ? 0U : 127U;
        (void)custom_midi_apply_cc(127U, g_cc127_value);
        g_dirty = true;
        break;
    default: break;
    }
}

static void led_pulse(uint8_t gesture)
{
    g_led_pulse = gesture == GESTURE_LONG ? RESONA_LED_PULSE_LONG : RESONA_LED_PULSE;
    g_led_until = now() + LED_PULSE_MS;
}

static void poll_led(void)
{
    static uint32_t led_last = UINT32_MAX; /* sentinel: no LED value is ~0u */
    uint32_t t = now();
    uint32_t led;

    if (g_bypass) {
        led = ((t / LED_BYPASS_FLASH_MS) & 1U) ? RESONA_LED_BYPASS : RESONA_LED_OFF;
    } else if (g_led_pulse && (int32_t)(t - g_led_until) < 0) {
        led = g_led_pulse;
    } else {
        g_led_pulse = 0U;
        led = (g_editing || g_preset_browse || g_scene_browse || g_preset_conflict || g_preset_save_as ||
               g_reorder_mode ||
               g_view == BOX_VIEW_EDITOR || g_view == BOX_VIEW_ADD ||
               g_view == BOX_VIEW_PICKER || g_view == BOX_VIEW_SCENES) ? RESONA_LED_EDIT : RESONA_LED_HOVER;
    }
    if (led != led_last) {
        led_last = led;
        P->led_set(led);
    }
}

/* ---- rendering ----------------------------------------------------------------- */

static void present_all(void)
{
    P->screen_present(0, 0, 0, 0);
}

static void render_ui(void)
{
    box_ui_render_state_t state;
    box_ui_row_t rows[BOX_UI_MAX_ROWS];
    char values[BOX_UI_MAX_ROWS][16];
    static char preset_name[BOX_PRESET_NAME_LEN + 1U];
    uint32_t t = now();
    uint8_t count;
    int shown_slot;

    sync_platform();
    update_tile_window();
    count = effect_count();
    memset(&state, 0, sizeof(state));
    memset(rows, 0, sizeof(rows));
    memset(values, 0, sizeof(values));
    state.view = g_view;
    state.selected_main_item = g_selected_main_item;
    state.selected_effect = g_selected_effect;
    state.effect_count = count;
    state.effect_first = g_tile_first;
    state.effect_slot = g_view == BOX_VIEW_MAIN && g_scene_index == 1U;
    state.reorder_mode = g_reorder_mode;
    state.preset_browse = g_preset_browse;
    state.preset_save = g_preset_browse || g_preset_conflict || g_preset_save_as;
    state.preset_conflict = g_preset_conflict;
    state.preset_save_as = g_preset_save_as;
    state.preset_text_visible = g_preset_text_visible;
    state.preset_saved = g_preset_saved;
    state.preset_dirty = g_preset_dirty;
    state.editing = g_editing;
    state.global_eq_enabled = g_eq_enabled != 0;
    state.effects_bypass = g_bypass != 0;
    if (g_view == BOX_VIEW_MAIN && g_enc2_popup_until && (int32_t)(t - g_enc2_popup_until) < 0) {
        fill_enc2_popup();
        state.enc2_popup = true;
        state.enc2_popup_title = g_enc2_popup_title;
        state.enc2_popup_value = g_enc2_popup_value;
    }
    if (g_view == BOX_VIEW_MAIN && g_volume_popup_until && (int32_t)(t - g_volume_popup_until) < 0) {
        state.volume_popup = true;
    }
    state.master_volume = (uint8_t)clamp_int(g_volume, 0, 100);
    P->meters(&state.input_level, &state.output_level, NULL);
    memset(preset_name, 0, sizeof(preset_name));
    shown_slot = (g_preset_browse || g_preset_conflict || g_preset_save_as) ?
                 g_preset_target : g_preset_slot;
    state.preset_index = (uint8_t)(shown_slot >= 0 ? shown_slot : 0);
    state.scene_index = (uint8_t)(((g_scene_browse ? g_scene_target :
                                    g_scene_index) > 0U) ?
                                   (g_scene_browse ? g_scene_target :
                                    g_scene_index) - 1U : 0U);
    state.scene_browse = g_scene_browse;
    for (uint32_t s = 0U; s < CS_SCENE_COUNT; ++s) {
        if (g_scene_present[s]) {
            state.scene_present_mask |= (uint8_t)(1U << s);
        }
    }
    state.preset_valid = cs_slot_count() > 0;
    preset_name_for(shown_slot, preset_name, sizeof(preset_name));
    state.preset_name = preset_name;
    for (uint8_t i = 0U; i < count; ++i) {
        fx_t *x = &g_fx[i];

        state.effect_enabled[i] = x->enabled != 0U;
        state.effect_tripped[i] = x->fault != 0U;
        state.effect_parallel[i] = effect_parallel_active(i);
        state.effect_pack_name[i] = effect_builtin(i) ? NULL : effect_title(i);
        state.effect_art[i] = effect_builtin(i) ? (uint8_t)(x->engine - RESONA_ENGINE_GATE) : NONE;
    }

    if (g_view == BOX_VIEW_EDITOR) {
        uint8_t e = g_selected_effect;
        bool has_model = effect_has_model(e);
        uint8_t page_size = editor_page_size(e);
        uint8_t param_count;
        uint8_t first_item;
        uint8_t selected_item = 0U;
        uint8_t page_count;

        state.page_title = effect_title(e);
        state.selected_block_index = e;
        state.block_count = count;
        state.selector_is_model = has_model;
        state.selector_hidden = effect_is_pack(e);
        param_count = build_editor_rows(e, rows, values);
        for (uint8_t i = 0U; i < param_count; ++i) {
            rows[i].mapped = effect_param_mapped(e, i);
        }
        if (g_selected_row >= param_count) {
            g_selected_row = 0U;
        }
        if (has_model) {
            int bank = model_bank(e);
            int idx = g_model_edit >= 0 ? g_model_edit : model_browse_origin(e);

            if (bank < 0 || idx >= (int)g_model_count[bank]) {
                idx = -1; /* stale browse index after a models change */
            }

            if (g_fx[e].model == CG_PACK_AUTO_MODEL) {
                state.subtype_name = "AUTO";
                state.subtype_index = NONE;
                state.subtype_count = (uint8_t)g_model_count[bank];
            } else {
                state.subtype_name = idx >= 0 ? g_model_names[bank][idx] : "EMPTY SLOT";
                state.subtype_index = idx >= 0 ? (uint8_t)idx : NONE;
                state.subtype_count = (uint8_t)g_model_count[bank];
            }
        } else if (effect_engine(e) == RESONA_ENGINE_GATE) {
            state.subtype_name = g_fx[e].variant == 1U ? "AUTO GATE" : "GATE";
            state.subtype_index = (uint8_t)(g_fx[e].variant ? 1U : 0U);
            state.subtype_count = 2U;
        } else {
            state.subtype_name = effect_is_pack(e) ? NULL : effect_title(e);
            state.subtype_index = 0U;
            state.subtype_count = 1U;
        }
        page_count = param_count == 0U ? 1U :
            (uint8_t)((param_count + page_size - 1U) / page_size);
        if (g_editor_focus == BOX_EDITOR_FOCUS_MODEL) {
            selected_item = 0U;
            g_editor_page = 0U;
        } else if (g_editor_focus == BOX_EDITOR_FOCUS_PARAMETER) {
            selected_item = g_selected_row;
            g_editor_page = (uint8_t)(selected_item / page_size);
        } else if (g_editor_page >= page_count) {
            g_editor_page = 0U;
        }
        first_item = (uint8_t)(g_editor_page * page_size);
        state.rows = &rows[first_item];
        state.row_count = param_count > first_item ? (uint8_t)(param_count - first_item) : 0U;
        if (state.row_count > page_size) {
            state.row_count = page_size;
        }
        state.selected_row = selected_item >= first_item ? (uint8_t)(selected_item - first_item) : 0U;
        state.editor_focus = g_editor_focus;
        state.parameter_page = g_editor_page;
        state.parameter_page_count = page_count;
        state.editing = g_editing;
    } else if (g_view == BOX_VIEW_SETTINGS) {
        uint8_t total = build_settings_rows(rows, values);
        uint8_t first = (uint8_t)((g_settings_selected / 5U) * 5U);

        state.page_title = "RBOX95 SETTINGS";
        state.rows = &rows[first];
        state.row_count = (uint8_t)(total - first);
        if (state.row_count > 5U) {
            state.row_count = 5U;
        }
        state.selected_row = (uint8_t)(g_settings_selected - first);
        state.settings_index = g_settings_selected;
        state.settings_total = total;
        state.editing = g_editing;
    } else if (g_view == BOX_VIEW_PICKER) {
        uint8_t first;

        if (g_picker_selected >= g_pack_count) {
            g_picker_selected = g_pack_count ? (uint8_t)(g_pack_count - 1U) : 0U;
        }
        first = (uint8_t)((g_picker_selected / 5U) * 5U);
        uint8_t shown = (uint8_t)(g_pack_count - first);

        if (shown > 5U) {
            shown = 5U;
        }
        for (uint8_t i = 0U; i < shown; ++i) {
            const pack_item_t *it = &g_packs[first + i];

            set_row(rows, i, it->label, pack_value_label(it), it->state == PACK_OK);
        }
        state.page_title = g_picker_solo ? "SOLO EFFECT" : "ADD EFFECT";
        state.rows = rows;
        state.row_count = shown;
        state.selected_row = (uint8_t)(g_picker_selected - first);
        state.settings_index = g_picker_selected;
        state.settings_total = g_pack_count;
    } else if (g_view == BOX_VIEW_ADD) {
        uint8_t total = build_add_rows(rows, values);
        uint8_t first = (uint8_t)((g_add_selected / 5U) * 5U);

        state.page_title = "ADD EFFECT";
        state.rows = &rows[first];
        state.row_count = (uint8_t)(total - first);
        if (state.row_count > 5U) {
            state.row_count = 5U;
        }
        state.selected_row = (uint8_t)(g_add_selected - first);
        state.settings_index = g_add_selected;
        state.settings_total = total;
    } else if (g_view == BOX_VIEW_SCENES) {
        uint8_t total = build_scenes_rows(rows, values);
        uint8_t first = (uint8_t)((g_scenes_selected / 5U) * 5U);

        state.page_title = "SCENES";
        state.rows = &rows[first];
        state.row_count = (uint8_t)(total - first);
        if (state.row_count > 5U) {
            state.row_count = 5U;
        }
        state.selected_row = (uint8_t)(g_scenes_selected - first);
        state.settings_index = g_scenes_selected;
        state.settings_total = total;
    } else if (g_view == BOX_VIEW_GLOBAL_EQ) {
        state.global_eq_selected = g_global_eq_selected;
        memcpy(state.global_eq_bands, g_eq_bands, sizeof(state.global_eq_bands));
        state.global_eq_level_steps = g_eq_level;
        state.editing = g_editing;
    }

    box_ui_render(g_fb, &state);
    if (g_toast) {
        box_ui_render_toast(g_fb, "CHAIN", g_toast);
    }
    if (g_view == BOX_VIEW_MAIN) {
        g_main_state = state;
        g_main_state.rows = NULL;
        g_meter_in = state.input_level;
        g_meter_out = state.output_level;
        g_meter_valid = true;
    } else {
        g_meter_valid = false;
    }
    present_all();
    g_dirty = false;
}

/* ---- input --------------------------------------------------------------------- */

static void handle_input(const resona_event *e)
{
    if (g_toast && e->kind != RESONA_EVENT_TURN) {
        g_toast = NULL;
    }
    if (g_solo_active && g_view == BOX_VIEW_EDITOR) {
        /* A solo effect owns the editor: Encoder 1 works as usual there,
         * Encoder 2 is the volume (as in any editor), Encoder 1 long-press
         * goes back to Settings and reloads the chain. Gesture actions,
         * preset save and mapping are suppressed while solo runs. */
        if (e->kind == RESONA_EVENT_TURN) {
            if (e->input == RESONA_INPUT_SELECTOR) {
                if (g_editing) {
                    edit_editor_selection(e->value);
                } else {
                    move_editor_focus(e->value);
                }
            } else {
                adjust_master_volume(e->value);
            }
        } else if (e->kind == RESONA_EVENT_CLICK &&
                   e->input == RESONA_INPUT_SELECTOR) {
            primary_action();
        } else if (e->kind == RESONA_EVENT_LONG &&
                   e->input == RESONA_INPUT_SELECTOR) {
            solo_exit();
        }
        return;
    }
    if (g_view == BOX_VIEW_PICKER) {
        picker_input(e);
        return;
    }
    if (g_view == BOX_VIEW_SCENES) {
        scenes_input(e);
        return;
    }
    if (e->kind == RESONA_EVENT_TURN) {
        if (e->input == RESONA_INPUT_SELECTOR) {
            if (g_view == BOX_VIEW_MAIN) {
                move_main(e->value);
            } else if (g_view == BOX_VIEW_EDITOR) {
                if (g_editing) {
                    edit_editor_selection(e->value);
                } else {
                    move_editor_focus(e->value);
                }
            } else if (g_view == BOX_VIEW_SETTINGS) {
                if (g_editing) {
                    edit_setting(e->value);
                } else {
                    g_settings_selected = step_index_clamped(g_settings_selected, e->value, settings_row_count());
                    g_restart_confirm = false;
                }
            } else if (g_view == BOX_VIEW_GLOBAL_EQ) {
                move_global_eq(e->value);
            } else if (g_view == BOX_VIEW_ADD) {
                move_add_selection(e->value);
            }
        } else if (g_view == BOX_VIEW_EDITOR) {
            /* Inside an effect editor, Encoder 2 is the volume knob, mapped parameter or not
             * (the mapping still applies from the main page); Encoder 1 edits parameters here. */
            adjust_master_volume(e->value);
        } else {
            edit_mapped_value(e->value);
            if (g_view == BOX_VIEW_MAIN && enc2_mapped()) {
                fill_enc2_popup();
                g_enc2_popup_until = now() + POPUP_MS;
            }
        }
    } else if (e->kind == RESONA_EVENT_CLICK || e->kind == RESONA_EVENT_DOUBLE) {
        if (e->input == RESONA_INPUT_SELECTOR) {
            if (e->kind == RESONA_EVENT_DOUBLE) {
                save_action();
            } else {
                primary_action();
            }
        } else if (g_view == BOX_VIEW_MAIN && e->kind == RESONA_EVENT_CLICK) {
            if (g_gesture_actions[GESTURE_PRESS] != ACTION_BYPASS) {
                led_pulse(GESTURE_PRESS);
            }
            perform_action(g_gesture_actions[GESTURE_PRESS]);
        }
    } else if (e->kind == RESONA_EVENT_LONG) {
        if (e->input == RESONA_INPUT_SELECTOR) {
            encoder1_long_action();
        } else if (current_control_is_enc2_mapped()) {
            if (clear_enc2_mapping()) {
                led_pulse(GESTURE_LONG);
            }
        } else if (assign_enc2_from_view()) {
            led_pulse(GESTURE_LONG);
        } else if (g_view == BOX_VIEW_MAIN) {
            if (g_gesture_actions[GESTURE_LONG] != ACTION_BYPASS) {
                led_pulse(GESTURE_LONG);
            }
            perform_action(g_gesture_actions[GESTURE_LONG]);
        }
    }
}

/* ---- the app ------------------------------------------------------------------- */

static void restore_missing_packs(void)
{
    bool changed = false;

    for (uint8_t i = 0U; i < g_fx_count; ++i) {
        fx_t *x = &g_fx[i];
        fx_t item;

        if (!x->missing) {
            continue;
        }
        if (x->kind == FX_KIND_FACTORY) {
            uint32_t model = x->model == CG_PACK_AUTO_MODEL ?
                             RESONA_EFFECT_AUTO_MODEL : x->model;

            if (cg_create_factory(&item, x->engine, model, x->variant) != RESONA_OK) {
                continue;
            }
        } else {
            int rc;

            if (!x->pack_id[0]) {
                continue;
            }
            rc = cg_create_pack(&item, x->pack_id, x->pack_crc32);
            if (rc == RESONA_ERR_PACK_CRC) {
                rc = cg_create_pack(&item, x->pack_id, 0U); /* pack updated */
            }
            if (rc != RESONA_OK) {
                continue;
            }
        }
        item.enabled = x->enabled;
        /* Reapply the placeholder's retained Q values (as apply_slot does
         * from a slot record) instead of falling back to defaults. */
        for (uint32_t p = 0U; p < x->missing_q_count && p < item.param_count &&
                             p < CG_MAX_PARAMS; ++p) {
            resona_effect_param q;
            float span;

            if (cg_param_info(&item, p, &q) != RESONA_OK) {
                continue;
            }
            span = q.max - q.min;
            if (span <= 0.0f) {
                continue;
            }
            (void)cg_param_set_value(&item, p,
                                     q.min + ((float)x->missing_q[p] / 65535.0f) * span);
        }
        cg_destroy_item(x);
        *x = item;
        changed = true;
    }
    if (changed && cg_rebuild(g_bypass != 0) != RESONA_OK) {
        show_toast("CHAIN REBUILD FAILED");
    }
    if (changed) {
        g_preset_dirty = true;
        g_dirty = true;
    }
}

static int app_init(void *state, const resona_platform *platform)
{
    char line[64];
    int active;

    (void)state;
    P = platform;
    uint32_t t0 = now();
    if (P->version != RESONA_PLATFORM_VERSION ||
        P->size < offsetof(resona_platform, effects_status) + sizeof(P->effects_status)) {
        return -1;
    }
    P->device_info(&g_dev);
    P->screen_begin(&g_fb, &g_stride);
    if (!g_fb || g_stride != BOX_UI_WIDTH) {
        return -1;
    }
    cg_init(P);
    cs_register_extension(CS_MIDI_MAP_MAGIC);
    cs_init(P);
    preset_migrate_init(P); /* TEMPORARY migration init */
    store_load_settings();
    /* Stepped store writes run from this timer (started before the solo
     * branch: solo_mode_begin's failure paths also save settings). */
    (void)P->timer_start(TIMER_STORE, 20U, 0U);
    if (g_solo_cfg_active && solo_mode_begin()) {
        /* Reboot-solo: the picked pack plays as the preset and draws its
         * own screen. The graph is never taken (effects_begin skipped). */
        g_dirty = true;
        return 0;
    }
    load_user_catalog(); /* before scan_entries: pack-ID fallbacks read it */
    load_custom_midi();
    scan_entries();
    scan_slots();
    active = g_preset_slot;
    if (active < 0 || active >= cs_slot_count()) {
        active = 0;
    }
    g_preset_slot = active;
    int rc = P->effects_begin();
    if (rc != RESONA_OK) {
        snprintf(line, sizeof(line), "rbox95: effects_begin failed (%d)", rc);
        P->log(line);
        return rc;
    }
    cs_slot_t *slot = &g_slot_scratch;
    {
        bool loaded = false;

        if (g_boot_slot_valid && g_boot_slot_index == active) {
            memcpy(slot, &g_boot_slot, sizeof(*slot));
            loaded = apply_slot(slot, active);
        } else if (cs_load_slot(active, slot) && apply_slot(slot, active)) {
            loaded = true;
        }
        if (g_solo_cfg_has_snapshot) {
            /* Legacy flag from a build that snapshotted the chain before a
             * reboot-solo: auto-discard policy — the snapshot is never
             * applied now; clear the flag once so it is not persisted
             * again. The stored slot loaded above stands. */
            g_solo_cfg_has_snapshot = false;
            store_save_settings();
        }
        if (!loaded) {
            /* No stored preset in the active slot: start with an empty
             * chain (cg_init zeroed it); effects are added from ADD. */
            (void)cg_rebuild(g_bypass != 0);
            clear_scenes();
            preset_settings_load(NULL, 0U);
            snapshot_base_from_live();
            g_preset_dirty = true;
        }
    }
    g_view = BOX_VIEW_MAIN;
    g_selected_main_item = MAIN_PRESET;
    g_selected_effect = 0U;
    g_editor_focus = BOX_EDITOR_FOCUS_BLOCK;
    g_settings_selected = SETTING_GLOBAL_EQ;
    g_global_eq_selected = 3U;
    g_preset_target = g_preset_slot;
    g_scene_index = 1U;
    g_scene_target = 1U;
    g_scene_browse = false;
    g_model_edit = -1;
    g_add_pack = -1;
    preset_blink_stop();
    sync_platform();
    sync_input_policy();
    midi_channel_refresh();
    (void)P->timer_start(TIMER_POLL, 500U, 0U);
    snprintf(line, sizeof(line), "rbox95: init %lums slot=%d",
             (unsigned long)(now() - t0), active);
    P->log(line);
    P->log("rbox95: ready");
    if (preset_migrate_available()) { /* TEMPORARY migration reminder */
        show_toast("Go to settings to migrate your presets.");
    }
    g_dirty = true;
    render_ui();
    return 0;
}

/* ---- web editor SysEx ------------------------------------------------------------
 *
 * The platform management channel (F0 7D 4E 43 ...) belongs to the firmware and
 * never reaches the app, so the Resona Box Web Editor cannot drive rbox95: it edits
 * the platform preset bank (50 slots, five factory blocks), which is suspended
 * while this app owns the audio graph. editor/index.html therefore speaks rbox95's
 * own protocol on a different header. Full spec in DEVELOPING.md.
 *
 * Frame: F0 7D 42 33 CMD SEQ args... F7                 (request, CMD < 0x40)
 *        F0 7D 42 33 CMD|0x40 SEQ STATUS payload... F7  (reply)
 * STATUS: 0 ok / 1 bad argument / 2 save needs confirm / 3 failed /
 * 4 out of memory / 5 CPU budget / 6 chain full (the last three name the
 * create/recreate refusal so the editor can alert specifically).
 * Request integers are u32/i32/f32, reply integers u8/u32/i32/f32 -- all in the
 * 7-bit-safe form of wx_put_u32 (five 7-bit groups, little-endian); strings are a
 * u8 length plus sanitized ASCII. Replies are kept to WX_FRAME_MAX bytes: BLE
 * MIDI hosts (Lab Control / phone BLE stacks) drop a single SysEx frame near
 * 256 bytes, so the editor and controller page through parameters, models,
 * packs and the saved-ID catalog, and GET_CHAIN trims titles only when a full
 * chain would exceed the budget.
 */
#define WX_CMD_HELLO 0x01U
#define WX_CMD_GET_CHAIN 0x02U
#define WX_CMD_GET_FX_PARAMS 0x03U
#define WX_CMD_SET_PARAM 0x04U
#define WX_CMD_SET_ENABLED 0x05U
#define WX_CMD_SET_MODEL 0x06U
#define WX_CMD_GET_MODELS 0x07U
#define WX_CMD_SET_VARIANT 0x08U
#define WX_CMD_GET_PACKS 0x09U
#define WX_CMD_ADD_PACK 0x0AU
#define WX_CMD_REMOVE_FX 0x0BU
#define WX_CMD_MOVE_FX 0x0CU
#define WX_CMD_GET_PRESETS 0x0DU
#define WX_CMD_LOAD_PRESET 0x0EU
#define WX_CMD_SAVE_PRESET 0x0FU
#define WX_CMD_SET_BYPASS 0x10U
#define WX_CMD_GET_SETTINGS 0x11U
#define WX_CMD_SET_SETTING 0x12U
#define WX_CMD_SET_EQ 0x13U
#define WX_CMD_GET_USER_CATALOG 0x14U
#define WX_CMD_ADD_USER_CATALOG 0x15U
#define WX_CMD_DEL_USER_CATALOG 0x16U
#define WX_CMD_GET_STORE_PAGE 0x17U
#define WX_CMD_SET_STORE_PAGE 0x18U
#define WX_CMD_RELOAD_STORE 0x19U
#define WX_CMD_SET_SCENE 0x1AU
#define WX_CMD_ADD_SCENE 0x1BU
#define WX_CMD_DELETE_SCENE 0x1CU
#define WX_CMD_RENAME_PRESET 0x1DU
#define WX_CMD_GET_CPU 0x1EU /* last recorded CPU % (i32, -1 = none) + cpu_max flag (u8) */
#define WX_CMD_GET_MIDI_MAP 0x1FU
#define WX_CMD_ADD_MIDI_MAP 0x20U
#define WX_CMD_DEL_MIDI_MAP 0x21U
#define WX_CMD_GET_PRESET_SETTINGS 0x22U
#define WX_CMD_SET_PRESET_SETTINGS 0x23U

#define WX_ST_OK 0U
#define WX_ST_ARG 1U
#define WX_ST_CONFIRM 2U /* save would overwrite a slot: resend with force=1 */
#define WX_ST_FAILED 3U
#define WX_ST_NO_MEM 4U /* refused: out of memory (effect_create / graph commit) */
#define WX_ST_CPU 5U    /* refused: CPU budget (RESONA_ERR_BUDGET) */
#define WX_ST_FULL 6U   /* refused: chain already holds CG_MAX_FX effects */

/* Map a create/recreate refusal onto a reply status the editor can name in
 * its short status/detail error, instead of the generic FAILED. Older
 * editors fall through to their generic failure text for the new codes. */
static uint8_t wx_status_for_rc(int rc)
{
    switch (rc) {
    case RESONA_OK: return WX_ST_OK;
    case RESONA_ERR_NO_MEMORY: return WX_ST_NO_MEM;
    case RESONA_ERR_BUDGET: return WX_ST_CPU;
    case RESONA_ERR_FULL: return WX_ST_FULL;
    default: return WX_ST_FAILED;
    }
}

#define WX_BUF_MAX 504U /* payload budget inside one 512-byte midi_send */
/* A single reply frame is kept within this many bytes so it survives BLE MIDI
 * transports/hosts that cap one SysEx message below 256 bytes. */
#define WX_FRAME_MAX 240U

typedef struct {
    uint8_t buf[WX_BUF_MAX];
    uint32_t len;
    bool overflow;
} wx_buf_t;

typedef struct {
    const uint8_t *p;
    uint32_t len;
    uint32_t at;
    bool ok;
} wx_rd_t;

static void wx_put_raw(wx_buf_t *b, uint8_t v)
{
    if (b->len < WX_BUF_MAX) {
        b->buf[b->len++] = v;
    } else {
        b->overflow = true;
    }
}

/* One raw byte. Masked to 7 bits: a data byte >= 0x80 truncates the
 * SysEx frame at the platform, so never emit one. */
static void wx_put_u8(wx_buf_t *b, uint8_t v)
{
    wx_put_raw(b, (uint8_t)(v & 0x7FU));
}

static void wx_put_u32(wx_buf_t *b, uint32_t v)
{
    for (int i = 0; i < 5; ++i) {
        wx_put_raw(b, (uint8_t)(v & 0x7FU));
        v >>= 7;
    }
}

static void wx_put_i32(wx_buf_t *b, int32_t v)
{
    wx_put_u32(b, (uint32_t)v);
}

static void wx_put_f32(wx_buf_t *b, float v)
{
    uint32_t bits;

    memcpy(&bits, &v, sizeof(bits));
    wx_put_u32(b, bits);
}

static void wx_put_str(wx_buf_t *b, const char *s, uint32_t cap)
{
    uint32_t n = 0U;

    if (s) {
        while (n < cap && s[n] != '\0') {
            ++n;
        }
    }
    wx_put_u8(b, (uint8_t)n);
    for (uint32_t i = 0U; i < n; ++i) {
        uint8_t c = (uint8_t)s[i];

        wx_put_raw(b, (c >= 0x20U && c < 0x7FU) ? c : (uint8_t)'?');
    }
}

static uint8_t wx_get_u8(wx_rd_t *r)
{
    uint8_t v;

    if (!r->ok || r->at >= r->len) {
        r->ok = false;
        return 0U;
    }
    v = r->p[r->at++];
    if (v >= 0x80U) {
        r->ok = false;
        return 0U;
    }
    return v;
}

static uint32_t wx_get_u32(wx_rd_t *r)
{
    uint32_t v = 0U;

    for (int i = 0; i < 5; ++i) {
        v |= (uint32_t)wx_get_u8(r) << (7 * i);
    }
    return v;
}

static int32_t wx_get_i32(wx_rd_t *r)
{
    return (int32_t)wx_get_u32(r);
}

static float wx_get_f32(wx_rd_t *r)
{
    uint32_t bits = wx_get_u32(r);
    float v;

    memcpy(&v, &bits, sizeof(v));
    return v;
}

/* Reads a u8-length-prefixed string (mirror of wx_put_str). False on
 * truncation, overlong strings, or non-ASCII bytes. */
static bool wx_get_str(wx_rd_t *r, char *out, uint32_t cap)
{
    uint32_t n = wx_get_u8(r);

    if (!r->ok || n >= cap) {
        r->ok = false;
        return false;
    }
    for (uint32_t i = 0U; i < n; ++i) {
        uint8_t c = wx_get_u8(r);

        if (!r->ok) {
            return false;
        }
        out[i] = (char)c;
    }
    out[n] = '\0';
    return true;
}

/* One hex-encoded byte (two ASCII hex chars), for raw app_store paging:
 * SysEx payload bytes must stay below 0x80, so raw store bytes travel as hex. */
static bool wx_get_hexbyte(wx_rd_t *r, uint8_t *out)
{
    uint8_t hi = wx_get_u8(r);
    uint8_t lo = wx_get_u8(r);
    uint8_t h, l;

    if (!r->ok) {
        return false;
    }
    h = (hi >= '0' && hi <= '9') ? (uint8_t)(hi - '0') :
        (hi >= 'a' && hi <= 'f') ? (uint8_t)(hi - 'a' + 10U) :
        (hi >= 'A' && hi <= 'F') ? (uint8_t)(hi - 'A' + 10U) : 0xFFU;
    l = (lo >= '0' && lo <= '9') ? (uint8_t)(lo - '0') :
        (lo >= 'a' && lo <= 'f') ? (uint8_t)(lo - 'a' + 10U) :
        (lo >= 'A' && lo <= 'F') ? (uint8_t)(lo - 'A' + 10U) : 0xFFU;
    if (h == 0xFFU || l == 0xFFU) {
        r->ok = false;
        return false;
    }
    *out = (uint8_t)((h << 4) | l);
    return true;
}

static void wx_reply(uint32_t port, uint8_t cmd, uint8_t seq, uint8_t status,
                     const wx_buf_t *payload)
{
    uint8_t frame[WX_BUF_MAX + 8U]; /* header 7 + payload + F7 */
    uint32_t n = 0U;

    if (payload && payload->overflow) {
        return; /* over budget: drop rather than send a truncated state */
    }
    frame[n++] = 0xF0U;
    frame[n++] = 0x7DU;
    frame[n++] = 0x42U;
    frame[n++] = 0x33U;
    frame[n++] = (uint8_t)(cmd | 0x40U);
    frame[n++] = (uint8_t)(seq & 0x7FU);
    frame[n++] = (uint8_t)(status & 0x7FU);
    if (payload) {
        memcpy(frame + n, payload->buf, payload->len);
        n += payload->len;
    }
    frame[n++] = 0xF7U;
    (void)P->midi_send(port, frame, n);
}

static void wx_put_fx_header(wx_buf_t *b, uint8_t e, uint32_t title_cap)
{
    fx_t *x = effect_at(e);

    wx_put_u8(b, x ? x->kind : 0U);
    wx_put_u8(b, x ? x->engine : 0U);
    wx_put_u8(b, x ? x->variant : 0U);
    wx_put_u8(b, (x && x->enabled) ? 1U : 0U);
    wx_put_u8(b, x ? x->missing : 0U);
    wx_put_u8(b, x ? x->fault : 0U);
    wx_put_i32(b, model_selected(e)); /* bank position; -1 = auto/none/not a model */
    wx_put_u8(b, x ? x->param_count : 0U);
    wx_put_str(b, effect_title(e), title_cap);
}

/* Web-local setting ids for WX_CMD_SET_SETTING. */
enum { WX_SET_VOLUME, WX_SET_INPUT_GAIN, WX_SET_LOOPBACK, WX_SET_BT_ENABLE,
       WX_SET_BT_VOLUME, WX_SET_USB_VOLUME, WX_SET_MIDI_CHANNEL, WX_SET_USB_SPLIT,
       WX_SET_COUNT };

/* Persist a rebuilt user catalog; on success adopt it and refresh the
 * pack list (which also revives missing chain packs the ID now resolves). */
static int apply_user_catalog(cs_catalog_entry_t *next, int next_count)
{
    int rc = cs_save_user_catalog(next, next_count);

    if (rc == RESONA_OK) {
        memcpy(g_user_catalog, next, sizeof(g_user_catalog));
        g_user_catalog_count = (uint8_t)next_count;
        scan_entries();
        restore_missing_packs();
        g_dirty = true;
    }
    return rc;
}

static void wx_handle(const resona_app_event *ev)
{
    const uint8_t *d = ev->u.midi.data;
    uint32_t len = ev->u.midi.len;
    uint32_t port = ev->u.midi.port;
    uint8_t cmd;
    uint8_t seq;
    uint8_t status = WX_ST_OK;
    wx_rd_t r;
    wx_buf_t out;

    if (!d || len < 7U || d[0] != 0xF0U || d[1] != 0x7DU || d[2] != 0x42U ||
        d[3] != 0x33U || d[len - 1U] != 0xF7U) {
        return; /* not rbox95's protocol (reserved/native traffic is not ours) */
    }
    cmd = d[4];
    if (cmd >= 0x40U) {
        return; /* a reply-shaped frame, not a request */
    }
    seq = d[5];
    r.p = d + 6;
    r.len = len - 7U;
    r.at = 0;
    r.ok = true;
    memset(&out, 0, sizeof(out));

    switch (cmd) {
    case WX_CMD_HELLO:
        wx_put_u32(&out, 1U);
        wx_put_str(&out, RESONA_APP_ID, 48U);
        wx_put_str(&out, RESONA_APP_VERSION, 24U);
        wx_put_str(&out, RESONA_APP_NAME, 32U);
        break;
    case WX_CMD_GET_CHAIN: {
        /* Frame = 14 fixed bytes (7 header + 5 chain fields + 2 scene bytes)
         * + 13 fixed bytes per effect + title lengths. Trim titles only when
         * a large chain would push the reply past WX_FRAME_MAX. */
        uint32_t title_cap = 32U;
        uint32_t fixed = 14U + 13U * (uint32_t)g_fx_count;

        if (g_fx_count != 0U) {
            uint32_t avail = fixed < WX_FRAME_MAX ? (WX_FRAME_MAX - fixed) / g_fx_count : 0U;

            if (title_cap > avail) {
                title_cap = avail;
            }
        }
        wx_put_u8(&out, g_fx_count);
        wx_put_u8(&out, g_bypass ? 1U : 0U);
        wx_put_u8(&out, g_preset_slot >= 0 ? (uint8_t)g_preset_slot : 0U);
        wx_put_u8(&out, g_preset_dirty ? 1U : 0U);
        wx_put_u8(&out, (uint8_t)clamp_int(g_volume, 0, 100));
        for (uint8_t i = 0U; i < g_fx_count; ++i) {
            wx_put_fx_header(&out, i, title_cap);
        }
        /* Trailing scene fields (web editor): active scene and the
         * present-scene mask. Older editors simply never read them. */
        wx_put_u8(&out, g_scene_index);
        wx_put_u8(&out, scene_present_mask());
        break;
    }
    case WX_CMD_GET_FX_PARAMS: {
        uint32_t idx = wx_get_u32(&r);
        uint32_t start = wx_get_u32(&r);
        uint32_t count = wx_get_u32(&r);
        fx_t *x = (r.ok && idx < g_fx_count) ? effect_at((uint8_t)idx) : NULL;
        uint32_t total = x ? x->param_count : 0U;
        uint32_t end;

        if (!x) {
            status = WX_ST_ARG;
            break;
        }
        if (count > 6U) {
            count = 6U;
        }
        end = start + count;
        if (end > total) {
            end = total;
        }
        wx_put_u8(&out, (uint8_t)idx);
        wx_put_u32(&out, start);
        wx_put_u32(&out, total);
        for (uint32_t i = start; i < end; ++i) {
            resona_effect_param q;

            if (cg_param_info(x, i, &q) != RESONA_OK) {
                break;
            }
            wx_put_str(&out, q.name, sizeof(q.name));
            wx_put_str(&out, q.unit, sizeof(q.unit));
            wx_put_f32(&out, q.min);
            wx_put_f32(&out, q.max);
            wx_put_f32(&out, q.def);
            wx_put_f32(&out, q.step);
            wx_put_u32(&out, q.flags);
            wx_put_f32(&out, cg_param_value(x, i));
            if (out.overflow) {
                break;
            }
        }
        break;
    }
    case WX_CMD_SET_PARAM: {
        uint32_t idx = wx_get_u32(&r);
        uint32_t pidx = wx_get_u32(&r);
        float v = wx_get_f32(&r);
        fx_t *x = (r.ok && idx < g_fx_count) ? effect_at((uint8_t)idx) : NULL;

        if (!x || v != v) { /* bad index, or NaN (would poison the cache) */
            status = WX_ST_ARG;
            break;
        }
        scene_fade_finish(); /* explicit parameter write wins over a fade */
        if (cg_param_set_value(x, pidx, v) != RESONA_OK) {
            status = WX_ST_FAILED;
            break;
        }
        wx_put_f32(&out, cg_param_value(x, pidx));
        g_preset_dirty = true;
        g_dirty = true;
        break;
    }
    case WX_CMD_SET_ENABLED: {
        uint32_t idx = wx_get_u32(&r);
        uint32_t on = wx_get_u32(&r);
        fx_t *x = (r.ok && idx < g_fx_count) ? effect_at((uint8_t)idx) : NULL;

        if (!x) {
            status = WX_ST_ARG;
            break;
        }
        if ((x->enabled != 0U) != (on != 0U)) {
            toggle_effect((uint8_t)idx);
        }
        wx_put_u8(&out, x->enabled ? 1U : 0U);
        if ((x->enabled != 0U) != (on != 0U)) {
            status = WX_ST_FAILED;
        }
        break;
    }
    case WX_CMD_SET_MODEL: {
        uint32_t idx = wx_get_u32(&r);
        int32_t pos = wx_get_i32(&r);
        fx_t *x = (r.ok && idx < g_fx_count) ? effect_at((uint8_t)idx) : NULL;
        int bank = x ? model_bank((uint8_t)idx) : -1;
        int rc;

        if (!x || bank < 0 || pos < -1 || pos >= (int32_t)g_model_count[bank]) {
            status = WX_ST_ARG;
            break;
        }
        if (chain_locked_by_scenes()) {
            show_scene_lock_toast();
            wx_put_i32(&out, model_selected((uint8_t)idx));
            status = WX_ST_FAILED;
            break;
        }
        model_pending_flush(); /* apply any encoder scroll first, in order */
        rc = cg_recreate((uint8_t)idx,
                         pos < 0 ? RESONA_EFFECT_AUTO_MODEL :
                                   RESONA_ENTRY_INDEX(g_model_ids[bank][pos]),
                         x->variant, g_bypass != 0);
        if (rc != RESONA_OK) {
            show_toast(error_label(rc, false));
            status = wx_status_for_rc(rc);
        } else {
            g_preset_dirty = true;
            g_model_edit = model_selected((uint8_t)idx);
            scenes_on_structural_edit();
            g_dirty = true;
        }
        wx_put_i32(&out, model_selected((uint8_t)idx));
        break;
    }
    case WX_CMD_GET_MODELS: {
        uint32_t bank = wx_get_u32(&r);
        uint32_t start = wx_get_u32(&r);
        uint32_t count = wx_get_u32(&r);
        uint32_t total;
        uint32_t end;

        if (!r.ok || bank >= MODEL_BANKS) {
            status = WX_ST_ARG;
            break;
        }
        total = g_model_count[bank];
        if (count > 12U) {
            count = 12U;
        }
        end = start + count;
        if (end > total) {
            end = total;
        }
        wx_put_u32(&out, bank);
        wx_put_u32(&out, start);
        wx_put_u32(&out, total);
        for (uint32_t i = start; i < end; ++i) {
            wx_put_str(&out, g_model_names[bank][i], sizeof(g_model_names[bank][i]));
            wx_put_u32(&out, g_model_ids[bank][i]);
            if (out.overflow) {
                break;
            }
        }
        break;
    }
    case WX_CMD_SET_VARIANT: {
        uint32_t idx = wx_get_u32(&r);
        uint32_t var = wx_get_u32(&r);
        fx_t *x = (r.ok && idx < g_fx_count) ? effect_at((uint8_t)idx) : NULL;
        int rc;

        if (!x || !effect_builtin((uint8_t)idx) || var >= effect_variant_count((uint8_t)idx)) {
            status = WX_ST_ARG;
            break;
        }
        if (chain_locked_by_scenes()) {
            show_scene_lock_toast();
            wx_put_u8(&out, x->variant);
            status = WX_ST_FAILED;
            break;
        }
        model_pending_flush(); /* apply any encoder scroll first, in order */
        rc = cg_recreate((uint8_t)idx,
                         x->model == CG_PACK_AUTO_MODEL ? RESONA_EFFECT_AUTO_MODEL : x->model,
                         var, g_bypass != 0);
        if (rc != RESONA_OK) {
            show_toast(error_label(rc, false));
            wx_put_u8(&out, x->variant); /* payload present even on failure */
            status = wx_status_for_rc(rc);
            break;
        }
        wx_put_u8(&out, x->variant);
        g_preset_dirty = true;
        scenes_on_structural_edit();
        g_dirty = true;
        break;
    }
    case WX_CMD_GET_PACKS: {
        uint32_t start = wx_get_u32(&r);
        uint32_t count = wx_get_u32(&r);
        uint32_t total = g_pack_count;
        uint32_t end;

        if (!r.ok) {
            status = WX_ST_ARG;
            break;
        }
        catalog_refresh_factory_states();
        if (count > 16U) {
            count = 16U;
        }
        end = start + count;
        if (end > total) {
            end = total;
        }
        wx_put_u32(&out, start);
        wx_put_u32(&out, total);
        for (uint32_t i = start; i < end; ++i) {
            wx_put_u8(&out, g_packs[i].state); /* PACK_OK=0 is addable */
            wx_put_str(&out, g_packs[i].label, sizeof(g_packs[i].label));
            if (out.overflow) {
                break;
            }
        }
        break;
    }
    case WX_CMD_ADD_PACK: {
        uint32_t pack = wx_get_u32(&r);
        uint32_t pos = wx_get_u32(&r);
        int rc;

        if (!r.ok || pack >= g_pack_count || pos > g_fx_count) {
            status = WX_ST_ARG;
            break;
        }
        g_add_pack = (int)pack;
        rc = add_effect_now((int)pos);
        wx_put_u8(&out, g_fx_count);
        status = wx_status_for_rc(rc);
        g_dirty = true;
        break;
    }
    case WX_CMD_REMOVE_FX: {
        uint32_t idx = wx_get_u32(&r);
        uint8_t before;

        if (!r.ok || idx >= g_fx_count) {
            status = WX_ST_ARG;
            break;
        }
        before = g_fx_count;
        remove_effect_at((int)idx);
        wx_put_u8(&out, g_fx_count);
        status = (g_fx_count < before) ? WX_ST_OK : WX_ST_FAILED;
        g_dirty = true;
        break;
    }
    case WX_CMD_MOVE_FX: {
        uint32_t from = wx_get_u32(&r);
        uint32_t to = wx_get_u32(&r);

        if (!r.ok || from >= g_fx_count || to >= g_fx_count) {
            status = WX_ST_ARG;
            break;
        }
        if (chain_locked_by_scenes()) {
            show_scene_lock_toast();
            wx_put_u8(&out, g_fx_count);
            status = WX_ST_FAILED;
            break;
        }
        if (from != to) {
            cg_move_item((uint8_t)from, (uint8_t)to);
            if (cg_rebuild(g_bypass != 0) != RESONA_OK) {
                cg_move_item((uint8_t)to, (uint8_t)from);
                (void)cg_rebuild(g_bypass != 0);
                show_toast("MOVE FAILED");
                status = WX_ST_FAILED;
            } else {
                g_preset_dirty = true;
                enc2_on_move((int)from, (int)to);
                scenes_on_structural_edit();
                g_selected_effect = (uint8_t)to;
                g_selected_main_item = (uint8_t)(MAIN_EFFECT0 + to);
            }
        }
        wx_put_u8(&out, g_fx_count);
        g_dirty = true;
        break;
    }
    case WX_CMD_GET_PRESETS:
        wx_put_u8(&out, g_preset_slot >= 0 ? (uint8_t)g_preset_slot : 0U);
        wx_put_u8(&out, g_preset_dirty ? 1U : 0U);
        wx_put_u8(&out, (uint8_t)cs_slot_count());
        for (int i = 0; i < cs_slot_count(); ++i) {
            wx_put_u8(&out, g_slot_used[i] ? 1U : 0U);
            wx_put_str(&out, g_slot_names[i], sizeof(g_slot_names[i]) - 1U);
        }
        break;
    case WX_CMD_LOAD_PRESET: {
        int32_t slot = wx_get_i32(&r);

        if (!r.ok || slot < 0 || slot >= cs_slot_count()) {
            status = WX_ST_ARG;
            break;
        }
        if (!(g_slot_used[slot] ? load_slot((int)slot) : activate_empty_slot((int)slot))) {
            status = WX_ST_FAILED;
        }
        wx_put_u8(&out, (uint8_t)g_preset_slot);
        g_dirty = true;
        break;
    }
    case WX_CMD_SAVE_PRESET: {
        int32_t slot = wx_get_i32(&r);
        uint32_t force = wx_get_u32(&r);
        int rc;

        if (!r.ok || slot < 0 || slot >= cs_slot_count()) {
            status = WX_ST_ARG;
            break;
        }
        if ((int)slot != g_preset_slot) {
            /* Saving into another slot makes it active with the current chain
             * unsaved in it (the activate_empty_slot semantics, for any slot). */
            g_preset_slot = (int)slot;
            g_preset_dirty = true;
            g_preset_conflict = false;
            g_preset_save_as = false;
            g_preset_browse = false;
            preset_blink_stop();
        }
        rc = save_current_preset(force != 0U, false);
        wx_put_u8(&out, (uint8_t)g_preset_slot);
        wx_put_u8(&out, g_preset_dirty ? 1U : 0U);
        if (rc != 0) {
            status = g_preset_conflict ? WX_ST_CONFIRM : WX_ST_FAILED;
        }
        g_dirty = true;
        break;
    }
    case WX_CMD_RENAME_PRESET: {
        /* Args: slot i32, name string (1-5 printable ASCII — the rename
         * input cap; the slot record itself still stores names up to 15
         * chars, so older longer names load as before). Renames the
         * stored record only: the live chain and its dirty state are
         * untouched, so unsaved tweaks stay unsaved. Empty slots have
         * no record to rename. */
        int32_t slot = wx_get_i32(&r);
        char name[6]; /* rename input cap: 5 chars + NUL */
        bool name_ok = wx_get_str(&r, name, sizeof(name));
        bool valid = r.ok && name_ok && slot >= 0 && slot < cs_slot_count() &&
                     g_slot_used[slot] && name[0] != '\0';

        if (valid) {
            for (uint32_t i = 0U; name[i] != '\0'; ++i) {
                if (name[i] < 0x20 || name[i] > 0x7e) {
                    valid = false;
                    break;
                }
            }
        }
        if (!valid) {
            status = WX_ST_ARG;
        } else if (cs_store_busy()) {
            /* A queued save has not committed to flash yet: loading the
             * pre-commit record would drop its pending changes (including
             * a just-set PST1), and saving the rename would coalesce over
             * or overwrite that queued transaction. */
            status = WX_ST_FAILED;
        } else {
            cs_slot_t *rec = &g_slot_scratch;

            if (!cs_load_slot((int)slot, rec)) {
                status = WX_ST_FAILED;
            } else {
                int rc;

                memset(rec->name, 0, sizeof(rec->name));
                memcpy(rec->name, name, strlen(name));
                rc = cs_save_slot((int)slot, rec);
                if (rc != RESONA_OK) {
                    status = rc == RESONA_ERR_ARG ? WX_ST_ARG : WX_ST_FAILED;
                } else {
                    memcpy(g_slot_names[slot], rec->name,
                           sizeof(g_slot_names[slot]) - 1U);
                    g_slot_names[slot][16] = '\0';
                    g_dirty = true;
                }
            }
        }
        wx_put_u8(&out, (uint8_t)(slot >= 0 && slot < cs_slot_count() ? slot : 0));
        break;
    }
    case WX_CMD_GET_CPU: {
        /* Last recorded CPU + cpu_max flag, as determined on-device 1s
         * after the last add/remove. This never polls the platform: the
         * editor reads it once, 1.5s after its add/remove, and displays
         * the result without doing any comparison itself. */
        wx_put_i32(&out, g_cpu_last_valid ? (int32_t)g_cpu_last_pct : -1);
        wx_put_u8(&out, g_cpu_max ? 1U : 0U);
        break;
    }
    case WX_CMD_SET_BYPASS: {
        uint32_t on = wx_get_u32(&r);
        int want = on != 0U;

        if (!r.ok) {
            status = WX_ST_ARG;
            break;
        }
        if (want != g_bypass) {
            g_bypass = want;
            if (cg_rebuild(g_bypass != 0) != RESONA_OK) {
                g_bypass = g_bypass ? 0 : 1;
                (void)cg_rebuild(g_bypass != 0);
                show_toast("CHAIN REBUILD FAILED");
                status = WX_ST_FAILED;
            } else {
                g_preset_dirty = true;
                store_save_settings();
            }
        }
        wx_put_u8(&out, g_bypass ? 1U : 0U);
        g_dirty = true;
        break;
    }
    case WX_CMD_GET_SETTINGS: {
        int32_t v = 0;

        sync_platform();
        wx_put_i32(&out, g_volume);
        (void)P->setting_get(RESONA_SETTING_INPUT_GAIN, &v);
        wx_put_i32(&out, v);
        (void)P->setting_get(RESONA_SETTING_LOOPBACK, &v);
        wx_put_u8(&out, v ? 1U : 0U);
        (void)P->setting_get(RESONA_SETTING_BT_ENABLE, &v);
        wx_put_u8(&out, v ? 1U : 0U);
        (void)P->setting_get(RESONA_SETTING_BT_VOLUME, &v);
        wx_put_i32(&out, clamp_int((int)v, 0, 100));
        (void)P->setting_get(RESONA_SETTING_USB_VOLUME, &v);
        wx_put_i32(&out, clamp_int((int)v, 0, 100));
        (void)P->setting_get(RESONA_SETTING_MIDI_CHANNEL, &v);
        wx_put_i32(&out, clamp_int((int)v, 0, 16));
        wx_put_u8(&out, g_usb_split ? 1U : 0U); /* 1 = WET+DRY, 0 = WET ONLY */
        wx_put_u8(&out, g_eq_enabled ? 1U : 0U);
        wx_put_i32(&out, g_eq_level);
        for (uint8_t i = 0U; i < BOX_UI_GLOBAL_EQ_BANDS; ++i) {
            wx_put_i32(&out, g_eq_bands[i]);
        }
        break;
    }
    case WX_CMD_SET_SETTING: {
        uint32_t id = wx_get_u32(&r);
        int32_t val = wx_get_i32(&r);
        int32_t applied = 0;

        if (!r.ok || id >= WX_SET_COUNT) {
            status = WX_ST_ARG;
            break;
        }
        switch (id) {
        case WX_SET_VOLUME:
            if (set_volume((int)val) != 0) {
                status = WX_ST_FAILED;
                break;
            }
            sync_platform();
            applied = g_volume;
            break;
        case WX_SET_INPUT_GAIN:
            applied = clamp_int((int)val, -20, 20);
            if (P->setting_set(RESONA_SETTING_INPUT_GAIN, applied) != RESONA_OK) {
                status = WX_ST_FAILED;
            }
            break;
        case WX_SET_LOOPBACK:
            applied = val != 0;
            if (P->setting_set(RESONA_SETTING_LOOPBACK, applied) != RESONA_OK) {
                status = WX_ST_FAILED;
            }
            break;
        case WX_SET_BT_ENABLE:
            applied = val != 0;
            if (P->setting_set(RESONA_SETTING_BT_ENABLE, applied) != RESONA_OK) {
                status = WX_ST_FAILED;
            }
            break;
        case WX_SET_BT_VOLUME:
            applied = clamp_int((int)val, 0, 100);
            if (P->setting_set(RESONA_SETTING_BT_VOLUME, applied) != RESONA_OK) {
                status = WX_ST_FAILED;
            }
            break;
        case WX_SET_USB_VOLUME:
            applied = clamp_int((int)val, 0, 100);
            if (P->setting_set(RESONA_SETTING_USB_VOLUME, applied) != RESONA_OK) {
                status = WX_ST_FAILED;
            }
            break;
        case WX_SET_MIDI_CHANNEL:
            applied = clamp_int((int)val, 0, 16);
            if (P->setting_set(RESONA_SETTING_MIDI_CHANNEL, applied) != RESONA_OK) {
                status = WX_ST_FAILED;
            }
            break;
        case WX_SET_USB_SPLIT: {
            bool split = val != 0;

            if (split != g_usb_split) {
                g_usb_split = split;
                cg_set_usb_stereo(!split);
                if (cg_rebuild(g_bypass != 0) != RESONA_OK) {
                    g_usb_split = !split;
                    cg_set_usb_stereo(split);
                    (void)cg_rebuild(g_bypass != 0);
                    show_toast("USB OUT FAILED");
                    status = WX_ST_FAILED;
                } else {
                    store_save_settings();
                }
            }
            applied = g_usb_split ? 1 : 0;
            break;
        }
        default:
            status = WX_ST_ARG;
            break;
        }
        wx_put_i32(&out, applied);
        g_dirty = true;
        break;
    }
    case WX_CMD_SET_EQ: {
        uint32_t enabled = wx_get_u32(&r);
        int32_t level = wx_get_i32(&r);
        int32_t bands[BOX_UI_GLOBAL_EQ_BANDS];
        uint32_t persist;

        for (uint8_t i = 0U; i < BOX_UI_GLOBAL_EQ_BANDS; ++i) {
            bands[i] = wx_get_i32(&r);
        }
        persist = wx_get_u32(&r);
        if (!r.ok) {
            status = WX_ST_ARG;
            break;
        }
        g_eq_enabled = enabled != 0U ? 1U : 0U;
        g_eq_level = (int8_t)clamp_int((int)level, -24, 24);
        for (uint8_t i = 0U; i < BOX_UI_GLOBAL_EQ_BANDS; ++i) {
            g_eq_bands[i] = (int8_t)clamp_int((int)bands[i], -30, 30);
        }
        if (eq_apply(persist != 0U) != 0) {
            status = WX_ST_FAILED;
        }
        g_dirty = true;
        break;
    }
    /* Scenes (SCENES-SPEC.md §3.3/§3.6): the same paths as the S box and
     * the Scenes screen, pending browse modes cancelled first (decision I,
     * as for MIDI scene selects). Every reply carries the resulting
     * active scene, present mask, and a command-specific third byte:
     * SET_SCENE the requested scene, ADD_SCENE the created scene (0 when
     * full), DELETE_SCENE the deleted scene (0 when there was none). */
    case WX_CMD_SET_SCENE: {
        uint32_t no = wx_get_u32(&r);
        uint8_t aux = 0U;

        if (!r.ok || no < 1U || no > SCENE_COUNT || !scene_is_present((uint8_t)no)) {
            status = WX_ST_ARG;
        } else {
            aux = (uint8_t)no;
            scene_cancel_pending();
            apply_scene((uint8_t)no); /* discards unsaved tweaks, no write (§3.4) */
            if (g_scene_index != (uint8_t)no) {
                status = WX_ST_FAILED; /* the switch rolled back (graph refused) */
            }
        }
        wx_put_u8(&out, g_scene_index);
        wx_put_u8(&out, scene_present_mask());
        wx_put_u8(&out, aux);
        g_dirty = true;
        break;
    }
    case WX_CMD_ADD_SCENE: {
        uint8_t next = scenes_next_number();
        uint8_t aux = 0U;

        if (next > SCENE_COUNT) {
            show_toast("SCENES FULL");
            status = WX_ST_FAILED;
        } else {
            aux = next;
            scene_cancel_pending();
            add_scene_now(); /* copies the live scene, switches to it (no write) */
        }
        wx_put_u8(&out, g_scene_index);
        wx_put_u8(&out, scene_present_mask());
        wx_put_u8(&out, aux);
        g_dirty = true;
        break;
    }
    case WX_CMD_DELETE_SCENE: {
        uint8_t no = g_scene_index;
        uint8_t aux = 0U;

        if (no <= 1U) {
            show_toast("CANNOT DELETE S1");
            status = WX_ST_FAILED;
        } else {
            scene_cancel_pending();
            delete_current_scene(); /* deletes the active scene, falls back to S1 */
            if (!scene_is_present(no)) {
                aux = no;
            } else {
                status = WX_ST_FAILED;
            }
        }
        wx_put_u8(&out, g_scene_index);
        wx_put_u8(&out, scene_present_mask());
        wx_put_u8(&out, aux);
        g_dirty = true;
        break;
    }
    case WX_CMD_GET_USER_CATALOG: {
        uint32_t start = wx_get_u32(&r);
        uint32_t count = wx_get_u32(&r);
        uint32_t total = g_user_catalog_count;
        uint32_t end;

        if (!r.ok) {
            status = WX_ST_ARG;
            break;
        }
        if (count > 2U) {
            count = 2U; /* two max-length rows stay under WX_FRAME_MAX */
        }
        end = start + count;
        if (end > total) {
            end = total;
        }
        wx_put_u32(&out, start);
        wx_put_u32(&out, total);
        for (uint32_t i = start; i < end; ++i) {
            wx_put_str(&out, g_user_catalog[i].name, sizeof(g_user_catalog[i].name));
            wx_put_str(&out, g_user_catalog[i].id, sizeof(g_user_catalog[i].id));
        }
        break;
    }
    case WX_CMD_ADD_USER_CATALOG: {
        static cs_catalog_entry_t next_cat[CS_USER_CATALOG_MAX];
        char name[24];
        char id[61];
        int found = -1;
        int nc = g_user_catalog_count;
        int rc;

        if (!wx_get_str(&r, name, sizeof(name)) ||
            !wx_get_str(&r, id, sizeof(id))) {
            status = WX_ST_ARG;
            break;
        }
        memcpy(next_cat, g_user_catalog, sizeof(next_cat));
        for (int i = 0; i < nc; ++i) {
            if (same_name(name, g_user_catalog[i].name)) {
                found = i;
                break;
            }
        }
        if (found < 0) {
            if (nc >= (int)CS_USER_CATALOG_MAX) {
                status = WX_ST_FAILED; /* catalog full (20) */
                break;
            }
            found = nc++;
        }
        memset(&next_cat[found], 0, sizeof(next_cat[found]));
        strncpy(next_cat[found].name, name, sizeof(next_cat[found].name) - 1U);
        strncpy(next_cat[found].id, id, sizeof(next_cat[found].id) - 1U);
        rc = apply_user_catalog(next_cat, nc);
        status = rc == RESONA_OK ? WX_ST_OK :
                 rc == RESONA_ERR_ARG ? WX_ST_ARG : WX_ST_FAILED;
        wx_put_u8(&out, g_user_catalog_count);
        break;
    }
    case WX_CMD_DEL_USER_CATALOG: {
        static cs_catalog_entry_t next_cat[CS_USER_CATALOG_MAX];
        uint32_t idx = wx_get_u32(&r);
        int nc = 0;
        int rc;

        if (!r.ok || idx >= g_user_catalog_count) {
            status = WX_ST_ARG;
            break;
        }
        for (int i = 0; i < (int)g_user_catalog_count; ++i) {
            if ((uint32_t)i != idx) {
                next_cat[nc++] = g_user_catalog[i];
            }
        }
        memset(&next_cat[nc], 0, sizeof(next_cat[nc]));
        rc = apply_user_catalog(next_cat, nc);
        status = rc == RESONA_OK ? WX_ST_OK :
                 rc == RESONA_ERR_ARG ? WX_ST_ARG : WX_ST_FAILED;
        wx_put_u8(&out, g_user_catalog_count);
        break;
    }
    case WX_CMD_GET_MIDI_MAP: {
        uint32_t start = wx_get_u32(&r);
        uint32_t count = wx_get_u32(&r);
        uint32_t total = g_custom_midi_count;
        uint32_t end;

        if (!r.ok) {
            status = WX_ST_ARG;
            break;
        }
        if (count > 4U) {
            count = 4U;
        }
        end = start + count;
        if (end > total) {
            end = total;
        }
        wx_put_u32(&out, start);
        wx_put_u32(&out, total);
        for (uint32_t i = start; i < end; ++i) {
            const cs_midi_map_entry_t *m = &g_custom_midi[i];

            wx_put_u8(&out, m->cc);
            wx_put_u8(&out, m->mode);
            wx_put_u8(&out, m->preset);
            wx_put_u32(&out, m->param_index);
            wx_put_u8(&out, m->kind);
            wx_put_u8(&out, m->engine);
            wx_put_str(&out, m->effect_label, sizeof(m->effect_label));
            wx_put_str(&out, m->param_name, sizeof(m->param_name));
            if (out.overflow) {
                break;
            }
        }
        break;
    }
    case WX_CMD_ADD_MIDI_MAP: {
        uint32_t cc = wx_get_u32(&r);
        uint32_t mode = wx_get_u32(&r);
        uint32_t preset = wx_get_u32(&r);
        uint32_t fx_idx = wx_get_u32(&r);
        uint32_t param_idx = wx_get_u32(&r);
        int rc;

        if (!r.ok) {
            status = WX_ST_ARG;
            break;
        }
        rc = custom_midi_add(cc, mode, preset, fx_idx, param_idx);
        status = rc == RESONA_OK ? WX_ST_OK :
                 rc == RESONA_ERR_ARG ? WX_ST_ARG : WX_ST_FAILED;
        wx_put_u8(&out, g_custom_midi_count);
        break;
    }
    case WX_CMD_DEL_MIDI_MAP: {
        uint32_t idx = wx_get_u32(&r);
        int rc;

        if (!r.ok) {
            status = WX_ST_ARG;
            break;
        }
        rc = custom_midi_del(idx);
        status = rc == RESONA_OK ? WX_ST_OK :
                 rc == RESONA_ERR_ARG ? WX_ST_ARG : WX_ST_FAILED;
        wx_put_u8(&out, g_custom_midi_count);
        break;
    }
    case WX_CMD_GET_PRESET_SETTINGS: {
        uint32_t slot = wx_get_u32(&r);
        uint32_t start = wx_get_u32(&r);
        uint32_t count = wx_get_u32(&r);
        const uint8_t *doc = NULL;
        uint32_t total = 0U;

        if (!r.ok || slot >= (uint32_t)cs_slot_count()) {
            status = WX_ST_ARG;
            break;
        }
        if ((int)slot == g_preset_slot) {
            doc = g_preset_settings;
            total = g_preset_settings_len;
        } else if (g_slot_used[slot]) {
            if (cs_load_slot((int)slot, &g_slot_scratch)) {
                doc = g_slot_scratch.settings;
                total = g_slot_scratch.settings_len;
            } else {
                status = WX_ST_FAILED;
                break;
            }
        }
        if (start > total) {
            status = WX_ST_ARG;
            break;
        }
        if (count > total - start) {
            count = total - start;
        }
        if (count > CS_PRESET_SETTINGS_MAX) {
            count = CS_PRESET_SETTINGS_MAX;
        }
        wx_put_u8(&out, (uint8_t)slot);
        wx_put_u32(&out, total);
        wx_put_u32(&out, CS_PRESET_SETTINGS_MAX);
        wx_put_u32(&out, start);
        wx_put_u8(&out, (uint8_t)count);
        for (uint32_t i = 0U; i < count; ++i) {
            wx_put_raw(&out, doc[start + i]);
        }
        break;
    }
    case WX_CMD_SET_PRESET_SETTINGS: {
        uint32_t slot = wx_get_u32(&r);
        uint32_t len = wx_get_u32(&r);
        uint8_t data[CS_PRESET_SETTINGS_MAX];
        cs_slot_t *rec = &g_slot_scratch;
        int rc;

        if (!r.ok || slot >= (uint32_t)cs_slot_count() ||
            (uint32_t)(r.len - r.at) != len) {
            status = WX_ST_ARG;
            break;
        }
        if (len > CS_PRESET_SETTINGS_MAX) {
            status = WX_ST_FULL;
            break;
        }
        for (uint32_t i = 0U; i < len; ++i) {
            data[i] = wx_get_u8(&r);
        }
        if (!r.ok || !cs_preset_settings_valid(data, len)) {
            status = WX_ST_ARG;
            break;
        }
        if (!g_slot_used[slot] || cs_store_busy()) {
            status = WX_ST_FAILED;
            break;
        }
        if (!cs_load_slot((int)slot, rec)) {
            status = WX_ST_FAILED;
            break;
        }
        memset(rec->settings, 0, sizeof(rec->settings));
        if (len != 0U) {
            memcpy(rec->settings, data, len);
        }
        rec->settings_len = (uint8_t)len;
        rc = cs_save_slot((int)slot, rec);
        if (rc != RESONA_OK) {
            status = rc == RESONA_ERR_ARG ? WX_ST_ARG :
                     wx_status_for_rc(rc) == WX_ST_OK ? WX_ST_FAILED :
                     wx_status_for_rc(rc);
            break;
        }
        if ((int)slot == g_preset_slot) {
            preset_settings_cfg_t cfg;

            (void)preset_settings_parse(data, len, &cfg);
            /* Build with the new pair first; only commit the globals if the
             * platform accepts the graph (a failed commit keeps the old one). */
            if (cg_rebuild_parallel(g_bypass != 0, cfg.parallel_block,
                                    cfg.parallel_mix) != RESONA_OK) {
                P->log("rbox95: preset settings rebuild failed");
                status = WX_ST_FAILED;
                break;
            }
            preset_settings_load(data, len);
            scene_fade_retime();
        }
        wx_put_u8(&out, (uint8_t)slot);
        break;
    }
    case WX_CMD_GET_STORE_PAGE: {
        static uint8_t chunk[160];
        static const char hexd[] = "0123456789abcdef";
        uint32_t off = wx_get_u32(&r);
        uint32_t count = wx_get_u32(&r);
        uint32_t total = P->app_store_size();

        if (!r.ok || off > total) {
            status = WX_ST_ARG;
            break;
        }
        /* Cap at 111 bytes: 18 fixed bytes + 2 hex bytes per byte stays at
         * WX_FRAME_MAX (and under the 127 raw-byte SysEx limit). */
        if (count == 0U || count > 111U) {
            count = 111U;
        }
        if (count > total - off) {
            count = total - off;
        }
        if (count > 0U && P->app_store_read(off, chunk, count) != RESONA_OK) {
            status = WX_ST_FAILED;
            break;
        }
        wx_put_u32(&out, off);
        wx_put_u32(&out, total);
        wx_put_u8(&out, (uint8_t)count);
        for (uint32_t i = 0U; i < count; ++i) {
            wx_put_raw(&out, (uint8_t)hexd[chunk[i] >> 4]);
            wx_put_raw(&out, (uint8_t)hexd[chunk[i] & 0xFU]);
        }
        break;
    }
    case WX_CMD_SET_STORE_PAGE: {
        static uint8_t chunk[160];
        uint32_t off = wx_get_u32(&r);
        uint32_t len = wx_get_u8(&r);
        uint32_t total = P->app_store_size();
        bool ok = r.ok && len <= 160U && off <= total && len <= total - off;

        for (uint32_t i = 0U; ok && i < len; ++i) {
            ok = wx_get_hexbyte(&r, &chunk[i]);
        }
        if (!ok) {
            status = WX_ST_ARG;
            break;
        }
        if (cs_store_busy()) {
            /* A stepped save is writing the store: a raw page under it
             * would be overwritten (or tear its directory commit).
             * The editor should retry once the save lands. */
            status = WX_ST_FAILED;
            break;
        }
        if (P->app_store_write(off, chunk, len) != RESONA_OK) {
            status = WX_ST_FAILED;
        } else {
            wx_put_u32(&out, off);
        }
        break;
    }
    case WX_CMD_RELOAD_STORE: {
        int was_bypass = g_bypass;
        bool was_split = g_usb_split;
        bool was_mute = g_mute_wet;
        uint8_t was_parallel_block = cg_parallel_block();
        uint8_t was_parallel_mix = cg_parallel_mix();

        /* Re-read everything from app_store after a raw import: directory,
         * settings, slot cache and the user catalog. The playing chain
         * itself is left alone, but it no longer necessarily matches the
         * (possibly different) active slot: treat the live chain as
         * unsaved content of that slot — dirty, scenes dropped, base
         * re-snapshotted — so a SAVE confirms instead of silently
         * overwriting the imported preset with stale scene state. */
        cs_init(P);
        load_user_catalog();
        load_custom_midi();
        scan_slots();
        store_load_settings();
        if (g_preset_slot >= 0 && g_preset_slot < cs_slot_count() &&
            cs_load_slot(g_preset_slot, &g_slot_scratch)) {
            preset_settings_load(g_slot_scratch.settings, g_slot_scratch.settings_len);
        } else {
            preset_settings_load(NULL, 0U);
        }
        scan_entries();
        if (g_bypass != was_bypass || g_usb_split != was_split ||
            g_mute_wet != was_mute ||
            cg_parallel_block() != was_parallel_block ||
            cg_parallel_mix() != was_parallel_mix) {
            if (cg_rebuild(g_bypass != 0) != RESONA_OK) {
                /* Keep the indicators on the graph that is still playing. */
                cg_set_parallel(was_parallel_block, was_parallel_mix);
                P->log("rbox95: reload-store rebuild failed");
            }
        }
        clear_scenes();
        snapshot_base_from_live();
        g_scene_index = 1U;
        g_scene_target = 1U;
        g_scene_browse = false;
        g_tables_dirty = true;
        g_stored_bypass = g_bypass;
        g_preset_dirty = true;
        g_preset_conflict = false;
        g_preset_browse = false;
        g_preset_save = false;
        g_preset_save_as = false;
        g_reorder_mode = false;
        g_editing = false;
        g_preset_target = g_preset_slot;
        g_dirty = true;
        break;
    }
    default:
        status = WX_ST_ARG;
        break;
    }

    wx_reply(port, cmd, seq, status, &out);
}

/* ---- MIDI control (SCENES-SPEC.md §3.10) ----------------------------------------
 * CC20 preset down, CC21 preset up, CC22 previous present scene (scene down),
 * CC23 next present scene (scene up), CC24 select scene by value
 * (0=S1, 1=S2, ...); Program
 * Change selects a preset slot directly (value 0 = slot 1). Any value
 * triggers. Reception follows Settings > MIDI CHANNEL (0 = OMNI). */
/* Cached MIDI channel: refreshed at init and on the 500 ms TIMER_POLL
 * (refresh_chain), so per-MIDI-event handling does no setting_get. Channel
 * changes made in Settings or via WX take effect within one poll tick;
 * until the first successful read the cache is invalid and every channel
 * is accepted (fail-open, as before caching). */
static int32_t g_midi_channel_cache;
static bool g_midi_channel_cache_valid;

static void midi_channel_refresh(void)
{
    int32_t ch = 0;

    if (P->setting_get(RESONA_SETTING_MIDI_CHANNEL, &ch) == RESONA_OK) {
        g_midi_channel_cache = ch;
        g_midi_channel_cache_valid = true;
    }
}

static bool midi_channel_ok(uint8_t status)
{
    int32_t ch;

    if (!g_midi_channel_cache_valid) {
        return true;
    }
    ch = g_midi_channel_cache;
    if (ch <= 0 || ch > 16) {
        return true; /* OMNI */
    }
    return (status & 0x0FU) == (uint8_t)(ch - 1);
}

/* Minimal BLE MIDI presence tracking for the Settings row: two scalars
 * updated in O(1) per BLE-port message, no sends, parsing or logging.
 * Redraws are requested only while Settings is open, so being off the
 * Settings page costs a handful of instructions per BLE message and
 * nothing else. */
static void ble_midi_note(const resona_app_event *ev)
{
    const uint8_t *d = ev->u.midi.data;

    if (!g_ble_midi_seen) {
        g_ble_midi_seen = true;
        if (g_view == BOX_VIEW_SETTINGS) {
            g_dirty = true;
        }
    }
    if (d && ev->u.midi.len >= 1U && (d[0] & 0xF0U) >= 0x80U &&
        (d[0] & 0xF0U) <= 0xE0U) {
        uint8_t ch = (uint8_t)((d[0] & 0x0FU) + 1U);

        if (ch != g_ble_midi_last_ch) {
            g_ble_midi_last_ch = ch;
            if (g_view == BOX_VIEW_SETTINGS) {
                g_dirty = true;
            }
        }
    }
}

static void midi_control_handle(const resona_app_event *ev)
{
    const uint8_t *d = ev->u.midi.data;
    uint32_t len = ev->u.midi.len;
    uint8_t kind;

    if (!d || len < 2U) {
        return;
    }
    kind = (uint8_t)(d[0] & 0xF0U);
    if (!midi_channel_ok(d[0])) {
        return;
    }
    if (kind == 0xB0U && len == 3U) {
        switch (d[1]) {
        case 20U:
            step_preset(-1);
            g_dirty = true;
            break;
        case 21U:
            step_preset(1);
            g_dirty = true;
            break;
        case 22U:
            scene_advance_dir(-1);
            g_dirty = true;
            break;
        case 23U:
            scene_advance_dir(1);
            g_dirty = true;
            break;
        case 24U: {
            uint8_t no = (uint8_t)(d[2] + 1U);

            if (d[2] <= 4U && scene_is_present(no)) {
                scene_cancel_pending();
                apply_scene(no);
            }
            break;
        }
        default:
            break;
        }
        if (d[1] < 20U || d[1] > 24U) {
            (void)custom_midi_apply_cc(d[1], d[2]);
        }
    } else if (kind == 0xC0U && len == 2U) {
        uint32_t slot = d[1];

        if (slot < (uint32_t)cs_slot_count()) {
            if (load_slot((int)slot)) {
                g_dirty = true;
            } else {
                show_toast("EMPTY SLOT");
            }
        }
    }
}

static void app_event(void *state, const resona_app_event *ev)
{
    (void)state;
    if (ev->kind == RESONA_APP_EV_TIMER && ev->u.timer.id == TIMER_STORE) {
        /* One stepped flash write per tick; runs even in solo/tuner
         * modes (store writes touch no chain state). A deferred reboot
         * fires as soon as the queue has drained. */
        cs_pump();
        preset_migrate_pump(); /* TEMPORARY migration step */
        if (g_reboot_after_store && !cs_store_busy()) {
            g_reboot_after_store = false;
            P->reboot(); /* does not return on the device */
        }
        return;
    }
    if (preset_migrate_busy()) {
        return; /* TEMPORARY: freeze UI/other events while migrating */
    }
    if (g_solo_mode) {
        /* Preset-chain solo: the pack owns both encoders (except Encoder 1
         * long-press, which reboots back to rbox95, as on the factory App). */
        if (ev->kind == RESONA_APP_EV_INPUT) {
            if (ev->u.input.input == RESONA_INPUT_SELECTOR &&
                ev->u.input.kind == RESONA_EVENT_LONG) {
                solo_reboot_exit();
            } else {
                (void)P->program_effect_screen_event(0U, &ev->u.input);
            }
        }
        return;
    }
    if (g_solo_active && ev->kind != RESONA_APP_EV_INPUT &&
        ev->kind != RESONA_APP_EV_AUDIO) {
        /* The chain is destroyed while tuning: MIDI, timer and change
         * events must not touch it until the tuner page is left. */
        return;
    }
    switch (ev->kind) {
    case RESONA_APP_EV_INPUT:
        /* Scene switches retarget a running fade from its live values;
         * manual parameter edits finish it inside their handlers. */
        handle_input(&ev->u.input);
        /* sync_input_policy() runs once at the app_event tail below. */
        g_dirty = true;
        break;
    case RESONA_APP_EV_MIDI:
        if (ev->u.midi.port == RESONA_MIDI_BLE) {
            ble_midi_note(ev);
        }
        midi_control_handle(ev);
        wx_handle(ev);
        break;
    case RESONA_APP_EV_TIMER:
        if (ev->u.timer.id == TIMER_STEP) {
            g_step_pending = false;
            g_last_step_ms = now();
            if (g_step_target >= 0 && g_step_target != g_preset_slot &&
                !load_slot(g_step_target)) {
                show_toast("EMPTY SLOT");
            }
        } else if (ev->u.timer.id == TIMER_MODEL) {
            model_pending_flush();
        } else if (ev->u.timer.id == TIMER_CPU) {
            cpu_check_after_op();
        } else if (ev->u.timer.id == TIMER_POLL) {
            refresh_chain();
        }
        break;
    case RESONA_APP_EV_AUDIO: {
        char line[48];

        snprintf(line, sizeof(line), "audio at %u frames", (unsigned)ev->u.audio.block_frames);
        P->log(line);
        g_dirty = true;
        break;
    }
    case RESONA_APP_EV_CHANGED:
        if (ev->u.changed.what == RESONA_CHANGED_MODELS) {
            scan_entries();
            restore_missing_packs();
            g_model_edit = -1;
            g_dirty = true;
        } else if (ev->u.changed.what == RESONA_CHANGED_GLOBAL) {
            sync_platform();
            g_dirty = true;
        }
        break;
    default:
        break;
    }
    /* MIDI/web/timer events can enter or leave browse modes the input
     * policy depends on; keep Encoder 1's double-click config in sync. */
    sync_input_policy();
}

static void app_frame(void *state, uint32_t ms)
{
    uint32_t t = now();

    (void)state;
    (void)ms;
    poll_led();
    if (g_toast && (int32_t)(t - g_toast_until) >= 0) {
        g_toast = NULL;
        g_dirty = true;
    }
    if (g_preset_saved && (int32_t)(t - g_preset_saved_until) >= 0) {
        g_preset_saved = false;
        g_preset_saved_until = 0U;
        g_dirty = true;
    }
    if (g_view == BOX_VIEW_MAIN && g_enc2_popup_until && (int32_t)(t - g_enc2_popup_until) >= 0) {
        g_enc2_popup_until = 0U;
        g_dirty = true;
    }
    if (g_view == BOX_VIEW_MAIN && g_volume_popup_until && (int32_t)(t - g_volume_popup_until) >= 0) {
        g_volume_popup_until = 0U;
        g_dirty = true;
    }
    /* Preset-name blink while a browse/save mode is pending (the renderer
     * hides the name when preset_text_visible is false). */
    if (g_preset_browse || g_preset_conflict || g_preset_save_as) {
        if ((int32_t)(t - g_preset_blink_next) >= 0) {
            g_preset_text_visible = !g_preset_text_visible;
            g_preset_blink_next = t + BLINK_MS;
            g_dirty = true;
        }
    } else if (!g_preset_text_visible) {
        g_preset_text_visible = true;
        g_dirty = true;
    }
    scene_fade_step(t);
    if (g_solo_mode) {
        solo_frame();
        return;
    }
    if (g_dirty) {
        render_ui();
        return;
    }
    if (g_view != BOX_VIEW_MAIN) {
        return;
    }
    {
        uint8_t in = 0, out = 0;

        P->meters(&in, &out, NULL);
        if (!g_meter_valid || in != g_meter_in || out != g_meter_out) {
            box_ui_render_meters(g_fb, in, out);
            g_meter_in = in;
            g_meter_out = out;
            g_meter_valid = true;
            P->screen_present(38, 8, 270, 11);
        }
    }
}

static const resona_app kApp = {
    RESONA_PLATFORM_VERSION, sizeof(resona_app),
    RESONA_APP_ID, RESONA_APP_NAME, RESONA_APP_VERSION, /* from resona.project.json */
    0U, 8192U, /* heap budget for temporary preset-migration buffers */
    app_init, app_event, app_frame,
};

const resona_app *resona_app_get(void)
{
    return &kApp;
}
