/* RBOX95 effect chain model and audio graph. GPL-3.0 licensed. No private DSP. */
#include "chain_graph.h"

#include <resona/libc.h>

#define CG_MAX_ROUTES (CG_MAX_FX + 12U)

static const resona_platform *P;
fx_t g_fx[CG_MAX_FX];
uint8_t g_fx_count;

typedef struct {
    resona_effect_route routes[CG_MAX_ROUTES];
    uint32_t count;
} graph_t;

static graph_t g_graph;

/* Parameter-metadata cache, keyed by effect handle: resona_effect_param is
 * immutable for a given handle (effects.h), but fetching it costs a platform
 * call, and the load/editor/scene paths used to refetch it 2-3x per parameter
 * per operation. Keying by handle (not by chain slot) keeps the cache valid
 * across fx_t copies/moves and staged replacements; cg_destroy_item clears
 * the slot so a recycled handle can never inherit stale metadata. Pool-full
 * (more live handles than slots) degrades to live fetches. */
#define CG_PARAM_CACHE_SLOTS 20U

typedef struct {
    resona_effect_handle handle; /* 0 = free slot */
    uint8_t count;               /* params fetched for this handle */
    uint16_t ok_mask;            /* bit i: params[i] fetched successfully */
    resona_effect_param params[CG_MAX_PARAMS];
} param_cache_t;

static param_cache_t g_param_cache[CG_PARAM_CACHE_SLOTS];

static param_cache_t *param_cache_find(resona_effect_handle handle)
{
    uint32_t i;

    if (handle == 0U) {
        return NULL;
    }
    for (i = 0U; i < CG_PARAM_CACHE_SLOTS; ++i) {
        if (g_param_cache[i].handle == handle) {
            return &g_param_cache[i];
        }
    }
    return NULL;
}

static param_cache_t *param_cache_claim(resona_effect_handle handle)
{
    uint32_t i;

    for (i = 0U; i < CG_PARAM_CACHE_SLOTS; ++i) {
        if (g_param_cache[i].handle == 0U) {
            memset(&g_param_cache[i], 0, sizeof(g_param_cache[i]));
            g_param_cache[i].handle = handle;
            return &g_param_cache[i];
        }
    }
    return NULL;
}

static void param_cache_invalidate(resona_effect_handle handle)
{
    param_cache_t *c = param_cache_find(handle);

    if (c) {
        memset(c, 0, sizeof(*c));
    }
}

/* USB capture: 0 = wet/dry split (default, matches stored settings byte 0),
 * 1 = stereo wet on both channels. */
static bool g_usb_stereo_wet;

void cg_set_usb_stereo(bool stereo)
{
    g_usb_stereo_wet = stereo;
}

/* Mute wet at Output: the tail is not routed to OUTPUT (monitoring from the
 * USB/Bluetooth buses still is), for listening to effects processed in the
 * DAW and returned over USB. Capture routes are unaffected. */
static bool g_mute_wet;

void cg_set_mute_wet(bool mute)
{
    g_mute_wet = mute;
}

/* Optional parallel pair from the active preset's PARALLEL setting: 1-based
 * earlier block number (0 = off) and PARALLEL_MIX percentage for that block. */
static uint8_t g_parallel_block;
static uint8_t g_parallel_mix = 50U;

void cg_set_parallel(uint8_t block, uint8_t mix)
{
    if (block < 1U || block > CG_MAX_FX) {
        g_parallel_block = 0U;
        g_parallel_mix = 50U;
        return;
    }
    if (mix < 1U || mix > 100U) {
        mix = 50U;
    }
    g_parallel_block = block;
    g_parallel_mix = mix;
}

uint8_t cg_parallel_block(void)
{
    return g_parallel_block;
}

uint8_t cg_parallel_mix(void)
{
    return g_parallel_mix;
}

void cg_init(const resona_platform *platform)
{
    P = platform;
    memset(g_fx, 0, sizeof(g_fx));
    g_fx_count = 0U;
    memset(g_param_cache, 0, sizeof(g_param_cache));
}

bool cg_has_entry_pack_id(void)
{
    if (!P) {
        return false;
    }
    /* Check size before touching the tail pointer: old firmware passes a shorter struct. */
    if (P->size < offsetof(resona_platform, entry_pack_id) +
                  sizeof(P->entry_pack_id)) {
        return false;
    }
    return P->entry_pack_id != NULL;
}

int cg_entry_pack_id(uint32_t entry, char *id, uint32_t cap)
{
    if (!id || cap == 0U) {
        return RESONA_ERR_ARG;
    }
    if (!cg_has_entry_pack_id()) {
        return RESONA_ERR_UNSUPPORTED;
    }
    return P->entry_pack_id(entry, id, cap);
}

/* ---- parameters ---------------------------------------------------------------- */

int cg_param_info(const fx_t *fx, uint32_t index, resona_effect_param *out)
{
    param_cache_t *c;
    int rc;

    if (!fx || !out || fx->handle == 0U || index >= CG_MAX_PARAMS ||
        index >= fx->param_count) {
        return RESONA_ERR_ARG;
    }
    memset(out, 0, sizeof(*out));
    c = param_cache_find(fx->handle);
    if (c && index < c->count && (c->ok_mask & (uint16_t)(1U << index))) {
        *out = c->params[index];
        return RESONA_OK;
    }
    if (!c) {
        /* First touch of this handle: fetch all its parameters once. */
        c = param_cache_claim(fx->handle);
        if (c) {
            uint32_t n = fx->param_count < CG_MAX_PARAMS ?
                         fx->param_count : CG_MAX_PARAMS;
            uint32_t i;

            for (i = 0U; i < n; ++i) {
                if (P->effect_param_info(fx->handle, i, &c->params[i]) == RESONA_OK) {
                    c->ok_mask |= (uint16_t)(1U << i);
                } else {
                    memset(&c->params[i], 0, sizeof(c->params[i]));
                }
            }
            c->count = (uint8_t)n;
            if (index < c->count && (c->ok_mask & (uint16_t)(1U << index))) {
                *out = c->params[index];
                return RESONA_OK;
            }
        }
    }
    /* Cache miss for this index (fetch failed or pool full): live fetch,
     * stored on success so later calls hit the cache. */
    rc = P->effect_param_info(fx->handle, index, out);
    if (rc == RESONA_OK && c && index < CG_MAX_PARAMS) {
        c->params[index] = *out;
        c->ok_mask |= (uint16_t)(1U << index);
        if (index >= c->count) {
            c->count = (uint8_t)(index + 1U);
        }
    }
    return rc;
}

float cg_param_value(const fx_t *fx, uint32_t index)
{
    if (!fx || index >= CG_MAX_PARAMS) {
        return 0.0f;
    }
    return fx->values[index];
}

bool cg_param_norm(const fx_t *fx, uint32_t index, float *norm)
{
    resona_effect_param q;
    float span;
    float n;

    if (!norm || cg_param_info(fx, index, &q) != RESONA_OK) {
        return false;
    }
    span = q.max - q.min;
    n = span > 0.0f ? (fx->values[index] - q.min) / span : 0.0f;
    *norm = !(n >= 0.0f) ? 0.0f : (n > 1.0f ? 1.0f : n); /* NaN-safe */
    return true;
}

/* Clamp + snap a value onto a parameter's grid: TOGGLE to min/max, CHOICE
 * to the nearest integer step, STEPPED to its step grid. (step is 0 for
 * TOGGLE/CHOICE per module.h, so the grid test alone never snaps them and
 * q16 round-trips would land a choice a hair below the intended index.) */
static float cg_quantize(const resona_effect_param *q, float value)
{
    if (!(q->max >= q->min)) {
        return q->min;
    }
    if (!(value >= q->min)) { /* also catches NaN */
        value = q->min;
    }
    if (value > q->max) {
        value = q->max;
    }
    if (q->flags & RESONA_PARAM_TOGGLE) {
        value = value <= q->min + (q->max - q->min) * 0.5f ? q->min : q->max;
    } else if (q->flags & RESONA_PARAM_CHOICE) {
        float r = value >= 0.0f ? value + 0.5f : value - 0.5f;

        if (r > 16777216.0f) {
            r = 16777216.0f;
        } else if (r < -16777216.0f) {
            r = -16777216.0f;
        }
        value = (float)(int32_t)r;
    } else if (q->step > 0.0f) {
        float steps = (value - q->min) / q->step;

        if (!(steps >= 0.0f)) {
            steps = 0.0f;
        }
        if (steps > 4000000000.0f) {
            steps = 4000000000.0f;
        }
        value = q->min + (float)(uint32_t)(steps + 0.5f) * q->step;
    }
    if (value < q->min) {
        value = q->min;
    }
    if (value > q->max) {
        value = q->max;
    }
    return value;
}

int cg_param_set_value(fx_t *fx, uint32_t index, float value)
{
    resona_effect_param q;

    if (!fx || value != value || index >= CG_MAX_PARAMS ||
        index >= fx->param_count || cg_param_info(fx, index, &q) != RESONA_OK) {
        return RESONA_ERR_ARG;
    }
    value = cg_quantize(&q, value);
    if (fx->handle != 0U && P->effect_param_set(fx->handle, index, value) != RESONA_OK) {
        return RESONA_ERR_ARG;
    }
    fx->values[index] = value;
    return RESONA_OK;
}

int cg_param_set_norm(fx_t *fx, uint32_t index, float norm)
{
    resona_effect_param q;

    if (!fx || cg_param_info(fx, index, &q) != RESONA_OK) {
        return RESONA_ERR_ARG;
    }
    norm = norm < 0.0f ? 0.0f : (norm > 1.0f ? 1.0f : norm);
    return cg_param_set_value(fx, index, q.min + norm * (q.max - q.min));
}

int cg_param_nudge(fx_t *fx, uint32_t index, int delta)
{
    resona_effect_param q;
    float v;
    float step;

    if (!fx || delta == 0 || cg_param_info(fx, index, &q) != RESONA_OK) {
        return RESONA_ERR_ARG;
    }
    v = fx->values[index];
    if (q.flags & RESONA_PARAM_TOGGLE) {
        step = q.max - q.min;
    } else if (q.flags & RESONA_PARAM_CHOICE) {
        step = 1.0f;
    } else if ((q.flags & RESONA_PARAM_STEPPED) && q.step > 0.0f) {
        step = q.step;
    } else if (q.step > 0.0f) {
        step = q.step;
    } else {
        step = (q.max - q.min) / 100.0f;
    }
    v += step * (float)delta;
    v = v < q.min ? q.min : (v > q.max ? q.max : v);
    return cg_param_set_value(fx, index, v);
}

int cg_seed_values(fx_t *fx)
{
    uint32_t n;

    if (!fx) {
        return RESONA_ERR_ARG;
    }
    memset(fx->values, 0, sizeof(fx->values));
    n = fx->param_count < CG_MAX_PARAMS ? fx->param_count : CG_MAX_PARAMS;
    for (uint32_t i = 0U; i < n; ++i) {
        resona_effect_param q;

        if (cg_param_info(fx, i, &q) != RESONA_OK) {
            continue;
        }
        fx->values[i] = cg_quantize(&q, q.def);
    }
    return RESONA_OK;
}

int cg_apply_values(fx_t *fx)
{
    uint32_t n;
    int first = RESONA_OK;

    if (!fx || fx->handle == 0U) {
        return RESONA_ERR_ARG;
    }
    n = fx->param_count < CG_MAX_PARAMS ? fx->param_count : CG_MAX_PARAMS;
    for (uint32_t i = 0U; i < n; ++i) {
        resona_effect_param q;

        if (cg_param_info(fx, i, &q) != RESONA_OK) {
            continue;
        }
        /* Write the quantized value back so the cache never diverges
         * from what the DSP was actually given. */
        float v = cg_quantize(&q, fx->values[i]);

        fx->values[i] = v;
        if (P->effect_param_set(fx->handle, i, v) != RESONA_OK && first == RESONA_OK) {
            first = RESONA_ERR_ARG;
        }
    }
    return first;
}

/* ---- creation ------------------------------------------------------------------ */

void cg_refresh(fx_t *fx)
{
    resona_effect_info info;

    if (!fx || fx->handle == 0U) {
        return;
    }
    memset(&info, 0, sizeof(info));
    info.version = 1U;
    info.size = sizeof(info);
    if (P->effect_info(fx->handle, &info) != RESONA_OK) {
        fx->fault = 1U;
        return;
    }
    memcpy(fx->name, info.name, sizeof(fx->name) - 1U);
    fx->name[sizeof(fx->name) - 1U] = '\0';
    memcpy(fx->pack_version, info.package_version, sizeof(fx->pack_version) - 1U);
    fx->pack_version[sizeof(fx->pack_version) - 1U] = '\0';
    fx->pack_entry = info.entry;
    fx->param_count = (uint8_t)(info.param_count < CG_MAX_PARAMS ? info.param_count : CG_MAX_PARAMS);
    fx->fault = (uint8_t)(info.fault != 0U ? 1U : 0U);
    /* The firmware-resolved model is the truth for AMP/NAM/Cab: an AUTO create
     * resolves to a concrete index here, so the editor selector starts from
     * the model that is actually playing instead of a stale AUTO. */
    if (fx->kind == FX_KIND_FACTORY && fx->engine >= RESONA_ENGINE_AMP &&
        info.model != RESONA_EFFECT_AUTO_MODEL) {
        uint32_t idx = info.model < 30U ? info.model :
                       RESONA_ENTRY_INDEX(info.model);

        if (idx < 30U) {
            fx->model = (uint8_t)idx;
        }
    }
}

int cg_create_factory(fx_t *fx, uint32_t engine, uint32_t model, uint32_t variant)
{
    resona_effect_source source;
    resona_effect_handle handle = 0U;
    int rc;

    if (!fx) {
        return RESONA_ERR_ARG;
    }
    /* Zero first so a failed create always leaves a clean placeholder
     * (callers may destroy the struct unconditionally). */
    memset(fx, 0, sizeof(*fx));
    if (engine < RESONA_ENGINE_GATE || engine > RESONA_ENGINE_CAB ||
        (model != RESONA_EFFECT_AUTO_MODEL && model >= 30U) || variant > 255U) {
        return RESONA_ERR_ARG;
    }
    resona_effect_source_init(&source, RESONA_EFFECT_FACTORY);
    source.engine = engine;
    source.model = model;
    source.variant = variant;
    rc = P->effect_create(&source, &handle);
    if (rc != RESONA_OK || handle == 0U) {
        fx->handle = 0U;
        return rc != RESONA_OK ? rc : RESONA_ERR_STATE;
    }
    fx->handle = handle;
    fx->kind = FX_KIND_FACTORY;
    fx->engine = (uint8_t)engine;
    fx->variant = (uint8_t)variant;
    fx->model = model == RESONA_EFFECT_AUTO_MODEL ? CG_PACK_AUTO_MODEL : (uint8_t)model;
    fx->enabled = 1U;
    cg_refresh(fx);
    cg_seed_values(fx);
    return RESONA_OK;
}

int cg_create_pack_version(fx_t *fx, const char *id, const char *version, uint32_t crc)
{
    resona_effect_source source;
    resona_effect_handle handle = 0U;
    int rc;

    if (!fx) {
        return RESONA_ERR_ARG;
    }
    memset(fx, 0, sizeof(*fx));
    if (!id || !id[0]) {
        return RESONA_ERR_ARG;
    }
    resona_effect_source_init(&source, RESONA_EFFECT_PACK);
    strncpy(source.id, id, sizeof(source.id) - 1U);
    source.id[sizeof(source.id) - 1U] = '\0';
    if (version && version[0]) {
        strncpy(source.package_version, version, sizeof(source.package_version) - 1U);
        source.package_version[sizeof(source.package_version) - 1U] = '\0';
    }
    source.crc32 = crc;
    rc = P->effect_create(&source, &handle);
    if (rc != RESONA_OK || handle == 0U) {
        fx->handle = 0U;
        return rc != RESONA_OK ? rc : RESONA_ERR_STATE;
    }
    fx->handle = handle;
    fx->kind = FX_KIND_PACK;
    fx->enabled = 1U;
    strncpy(fx->pack_id, id, CG_PACK_ID_BYTES);
    fx->pack_id[CG_PACK_ID_BYTES] = '\0';
    cg_refresh(fx);
    cg_seed_values(fx);
    return RESONA_OK;
}

int cg_create_pack(fx_t *fx, const char *id, uint32_t crc)
{
    return cg_create_pack_version(fx, id, NULL, crc);
}

int cg_destroy_item(fx_t *fx)
{
    int rc = RESONA_OK;

    if (!fx) {
        return RESONA_ERR_ARG;
    }
    if (fx->handle != 0U) {
        rc = P->effect_destroy(fx->handle);
        if (rc == RESONA_OK) {
            param_cache_invalidate(fx->handle);
            fx->handle = 0U; /* only forget handles the platform released */
        }
    }
    return rc;
}

/* ---- chain order --------------------------------------------------------------- */

int cg_insert_item(const fx_t *item, uint8_t at)
{
    fx_t copy;

    if (!item) {
        return RESONA_ERR_ARG;
    }
    if (g_fx_count >= CG_MAX_FX) {
        return RESONA_ERR_FULL;
    }
    /* Snapshot before the memmove (item may alias a chain slot) and reject
     * a handle already in the chain (double-destroy / self-loop hazard). */
    copy = *item;
    if (copy.handle != 0U) {
        for (uint8_t i = 0U; i < g_fx_count; ++i) {
            if (g_fx[i].handle == copy.handle) {
                return RESONA_ERR_ARG;
            }
        }
    }
    if (at > g_fx_count) {
        at = g_fx_count;
    }
    if (at < g_fx_count) {
        memmove(&g_fx[at + 1U], &g_fx[at], (size_t)(g_fx_count - at) * sizeof(g_fx[0]));
    }
    g_fx[at] = copy;
    g_fx_count++;
    return RESONA_OK;
}

int cg_remove_at(uint8_t at)
{
    if (at >= g_fx_count) {
        return RESONA_ERR_ARG;
    }
    if (at + 1U < g_fx_count) {
        memmove(&g_fx[at], &g_fx[at + 1U], (size_t)(g_fx_count - at - 1U) * sizeof(g_fx[0]));
    }
    g_fx_count--;
    memset(&g_fx[g_fx_count], 0, sizeof(g_fx[0]));
    return RESONA_OK;
}

void cg_move_item(uint8_t from, uint8_t to)
{
    fx_t item;

    if (from >= g_fx_count || to >= g_fx_count || from == to) {
        return;
    }
    item = g_fx[from];
    if (from < to) {
        memmove(&g_fx[from], &g_fx[from + 1U], (size_t)(to - from) * sizeof(g_fx[0]));
    } else {
        memmove(&g_fx[to + 1U], &g_fx[to], (size_t)(from - to) * sizeof(g_fx[0]));
    }
    g_fx[to] = item;
}

/* ---- graph --------------------------------------------------------------------- */

static int graph_connect_gain(uint32_t source, uint32_t destination,
                              uint8_t source_channel, uint8_t destination_channel,
                              float gain)
{
    if (g_graph.count >= CG_MAX_ROUTES) {
        return RESONA_ERR_FULL;
    }
    g_graph.routes[g_graph.count++] = (resona_effect_route){
        source, destination, gain, source_channel, destination_channel, 0U
    };
    return RESONA_OK;
}

static int graph_connect(uint32_t source, uint32_t destination,
                         uint8_t source_channel, uint8_t destination_channel)
{
    return graph_connect_gain(source, destination, source_channel, destination_channel,
                              1.0f);
}

static int graph_commit(void)
{
    resona_effect_graph g = {
        RESONA_EFFECTS_VERSION, sizeof(g), g_graph.count, g_graph.routes
    };

    return P->effects_graph_set(&g);
}

/* Route one or two chain tails to the device output and USB capture. In serial
 * mode tail2 is 0; a parallel pair at the end of the chain has two tails with
 * their mix gains. */
static int graph_sources(uint32_t tail1, float gain1, uint32_t tail2, float gain2)
{
    /* USB/Bluetooth monitoring to Output as on the factory App. USB capture to
     * the computer/DAW is either stereo wet (MAIN, the post-EQ device mix, on
     * both channels) or split for reamping: channel 1 wet tapped directly at
     * the chain tail (guitar only — MAIN would also capture the USB/Bluetooth
     * monitoring mixed into Output, loopback included), channel 2 dry guitar.
     * In bypass the tail is Guitar, so both channels are dry either way. */
    if (graph_connect(RESONA_EFFECT_USB, RESONA_EFFECT_OUTPUT, 0U, 0U) != RESONA_OK ||
        graph_connect(RESONA_EFFECT_USB, RESONA_EFFECT_OUTPUT, 1U, 1U) != RESONA_OK ||
        graph_connect(RESONA_EFFECT_BLUETOOTH, RESONA_EFFECT_OUTPUT, 0U, 0U) != RESONA_OK ||
        graph_connect(RESONA_EFFECT_BLUETOOTH, RESONA_EFFECT_OUTPUT, 1U, 1U) != RESONA_OK) {
        return RESONA_ERR_FULL;
    }
    if (!g_mute_wet) {
        if (graph_connect_gain(tail1, RESONA_EFFECT_OUTPUT, 0U, 0U, gain1) != RESONA_OK ||
            graph_connect_gain(tail1, RESONA_EFFECT_OUTPUT, 0U, 1U, gain1) != RESONA_OK) {
            return RESONA_ERR_FULL;
        }
        if (tail2 != 0U &&
            (graph_connect_gain(tail2, RESONA_EFFECT_OUTPUT, 0U, 0U, gain2) != RESONA_OK ||
             graph_connect_gain(tail2, RESONA_EFFECT_OUTPUT, 0U, 1U, gain2) != RESONA_OK)) {
            return RESONA_ERR_FULL;
        }
    }
    if (g_usb_stereo_wet) {
        if (graph_connect(RESONA_EFFECT_MAIN, RESONA_EFFECT_CAPTURE, 0U, 0U) != RESONA_OK ||
            graph_connect(RESONA_EFFECT_MAIN, RESONA_EFFECT_CAPTURE, 1U, 1U) != RESONA_OK) {
            return RESONA_ERR_FULL;
        }
    } else {
        if (graph_connect_gain(tail1, RESONA_EFFECT_CAPTURE, 0U, 0U, gain1) != RESONA_OK) {
            return RESONA_ERR_FULL;
        }
        if (tail2 != 0U &&
            graph_connect_gain(tail2, RESONA_EFFECT_CAPTURE, 0U, 0U, gain2) != RESONA_OK) {
            return RESONA_ERR_FULL;
        }
        if (graph_connect(RESONA_EFFECT_GUITAR, RESONA_EFFECT_CAPTURE, 0U, 1U) != RESONA_OK) {
            return RESONA_ERR_FULL;
        }
    }
    return RESONA_OK;
}

int cg_rebuild_parallel(bool bypass, uint8_t parallel_block, uint8_t parallel_mix)
{
    uint32_t prev = RESONA_EFFECT_GUITAR;
    uint32_t tail1 = RESONA_EFFECT_GUITAR;
    float gain1 = 1.0f;
    uint32_t tail2 = 0U;
    float gain2 = 0.0f;

    if (parallel_mix < 1U || parallel_mix > 100U) {
        parallel_mix = 50U;
    }
    g_graph.count = 0U;
    if (!bypass) {
        bool parallel_ok = false;
        uint8_t first = 0U;

        if (parallel_block >= 1U && parallel_block < g_fx_count &&
            g_fx[parallel_block - 1U].enabled &&
            g_fx[parallel_block - 1U].handle != 0U &&
            g_fx[parallel_block].enabled &&
            g_fx[parallel_block].handle != 0U) {
            parallel_ok = true;
            first = (uint8_t)(parallel_block - 1U);
        }
        if (parallel_ok) {
            uint8_t i;
            uint8_t next;
            float mix = (float)parallel_mix / 100.0f;

            for (i = 0U; i < first; ++i) {
                if (!g_fx[i].enabled || g_fx[i].handle == 0U) {
                    continue;
                }
                if (graph_connect(prev, g_fx[i].handle, 0U, 0U) != RESONA_OK) {
                    g_graph.count = 0U;
                    return RESONA_ERR_FULL;
                }
                prev = g_fx[i].handle;
            }
            /* Split before the pair; mix gains are applied at the branch
             * outputs so each effect still sees full level. */
            if (graph_connect(prev, g_fx[first].handle, 0U, 0U) != RESONA_OK ||
                graph_connect(prev, g_fx[first + 1U].handle, 0U, 0U) != RESONA_OK) {
                g_graph.count = 0U;
                return RESONA_ERR_FULL;
            }
            next = (uint8_t)(first + 2U);
            while (next < g_fx_count &&
                   (!g_fx[next].enabled || g_fx[next].handle == 0U)) {
                ++next;
            }
            if (next < g_fx_count) {
                uint32_t merge = g_fx[next].handle;

                if (graph_connect_gain(g_fx[first].handle, merge, 0U, 0U, mix) != RESONA_OK ||
                    graph_connect_gain(g_fx[first + 1U].handle, merge, 0U, 0U,
                                       1.0f - mix) != RESONA_OK) {
                    g_graph.count = 0U;
                    return RESONA_ERR_FULL;
                }
                prev = merge;
                for (i = (uint8_t)(next + 1U); i < g_fx_count; ++i) {
                    if (!g_fx[i].enabled || g_fx[i].handle == 0U) {
                        continue;
                    }
                    if (graph_connect(prev, g_fx[i].handle, 0U, 0U) != RESONA_OK) {
                        g_graph.count = 0U;
                        return RESONA_ERR_FULL;
                    }
                    prev = g_fx[i].handle;
                }
                tail1 = prev;
            } else {
                tail1 = g_fx[first].handle;
                gain1 = mix;
                tail2 = g_fx[first + 1U].handle;
                gain2 = 1.0f - mix;
            }
        } else {
            uint8_t i;

            for (i = 0U; i < g_fx_count; ++i) {
                if (!g_fx[i].enabled || g_fx[i].handle == 0U) {
                    continue;
                }
                if (graph_connect(prev, g_fx[i].handle, 0U, 0U) != RESONA_OK) {
                    g_graph.count = 0U;
                    return RESONA_ERR_FULL;
                }
                prev = g_fx[i].handle;
            }
            tail1 = prev;
        }
    }
    if (graph_sources(tail1, gain1, tail2, gain2) != RESONA_OK) {
        g_graph.count = 0U;
        return RESONA_ERR_FULL;
    }
    return graph_commit();
}

int cg_rebuild(bool bypass)
{
    return cg_rebuild_parallel(bypass, g_parallel_block, g_parallel_mix);
}

int cg_commit_dry(void)
{
    int rc;

    g_graph.count = 0U;
    rc = graph_sources(RESONA_EFFECT_GUITAR, 1.0f, 0U, 0.0f);
    if (rc != RESONA_OK) {
        g_graph.count = 0U;
        return RESONA_ERR_FULL;
    }
    return graph_commit();
}

int cg_clear_chain(void)
{
    int rc = cg_commit_dry();

    /* A failed commit preserves the live graph: its instances are still
     * routed and must NOT be destroyed (destroy requires unrouting
     * first). Leave the chain intact and let the caller abort/retry. */
    if (rc != RESONA_OK) {
        return rc;
    }
    for (uint8_t i = 0U; i < g_fx_count; ++i) {
        (void)cg_destroy_item(&g_fx[i]);
    }
    memset(g_fx, 0, sizeof(g_fx));
    g_fx_count = 0U;
    return RESONA_OK;
}

int cg_recreate(uint8_t index, uint32_t model, uint32_t variant, bool bypass)
{
    fx_t old;
    fx_t next;
    bool old_gone = false;
    int rc;

    if (index >= g_fx_count) {
        return RESONA_ERR_ARG;
    }
    old = g_fx[index];
    if (old.kind != FX_KIND_FACTORY) {
        return RESONA_ERR_ARG;
    }
    rc = cg_create_factory(&next, old.engine, model, variant);
    if (rc == RESONA_ERR_NO_MEMORY || rc == RESONA_ERR_BUDGET || rc == RESONA_ERR_FULL) {
        /* A second instance does not fit alongside the old one (large models):
         * unroute and destroy the old instance first, then create. If the
         * create still fails the slot keeps its identity as a placeholder
         * that a later models-change or preset reload can revive. */
        fx_t gone = old;

        g_fx[index].handle = 0U;
        rc = cg_rebuild(bypass);
        if (rc != RESONA_OK) {
            /* The preserved graph still routes the old instance: restore
             * the slot and fail without destroying anything. */
            g_fx[index] = old;
            return rc;
        }
        (void)cg_destroy_item(&gone);
        old_gone = true;
        rc = cg_create_factory(&next, old.engine, model, variant);
        if (rc != RESONA_OK) {
            g_fx[index] = old;
            g_fx[index].handle = 0U;
            g_fx[index].missing = 1U;
            (void)cg_rebuild(bypass);
            return rc;
        }
    } else if (rc != RESONA_OK) {
        return rc;
    }
    for (uint32_t i = 0U; i < old.param_count && i < next.param_count; ++i) {
        resona_effect_param q;

        if (cg_param_info(&next, i, &q) != RESONA_OK) {
            continue;
        }
        next.values[i] = cg_quantize(&q, old.values[i]);
    }
    rc = cg_apply_values(&next);
    if (rc != RESONA_OK) {
        /* The replacement never reached the graph: the old slot (still
         * assigned, unless it was already destroyed above) stands. */
        if (old_gone) {
            g_fx[index] = old;
            g_fx[index].handle = 0U;
            g_fx[index].missing = 1U;
            (void)cg_rebuild(bypass);
        }
        (void)cg_destroy_item(&next);
        return rc;
    }
    next.enabled = old.enabled;
    g_fx[index] = next;
    rc = cg_rebuild(bypass);
    if (rc != RESONA_OK) {
        if (old_gone) {
            g_fx[index] = old;
            g_fx[index].handle = 0U;
            g_fx[index].missing = 1U;
        } else {
            g_fx[index] = old;
        }
        (void)cg_rebuild(bypass);
        cg_destroy_item(&next);
        return rc;
    }
    if (!old_gone) {
        cg_destroy_item(&old);
    }
    return RESONA_OK;
}

