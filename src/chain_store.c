/* rbox95 App-owned settings and preset slots. GPL-3.0 licensed.
 *
 * Format v2 (see chain_store.h): explicit little-endian serialization,
 * a slot directory, and variable-length slot records. The directory is
 * written last on every save so a power cut mid-save leaves either the
 * old preset or an empty slot, never a torn record (per-entry CRCs
 * detect any mismatch on load). Buffers are static: no heap.
 *
 * Directory entries 0..CS_MAX_SLOTS-1 are preset slots; entry
 * CS_MAX_SLOTS (when present) holds the user catalog blob. Stores
 * written before the catalog existed have 12 entries; the first
 * catalog save expands the directory to 13 via compaction. */
#include "chain_store.h"

#include <resona/libc.h>

#define CS_DIR_OFFSET   128U
#define CS_DIR_HDR      16U
#define CS_ENTRY_BYTES  16U
#define CS_DIR_ENTRIES_MAX (CS_MAX_SLOTS + 2U)
#define CS_CATALOG_IDX  CS_MAX_SLOTS
#define CS_SNAPSHOT_IDX (CS_MAX_SLOTS + 1U)
#define CS_RECORD_BUF   2048U /* worst slot < 900; worst catalog blob < 1800 */
#define CS_COMPACT_BUF  (4096U - (CS_DIR_OFFSET + CS_DIR_HDR + CS_MAX_SLOTS * CS_ENTRY_BYTES))
#define CS_WRITE_CHUNK  256U

static const resona_platform *P;
static uint32_t g_store_size;
static int g_slots;   /* preset slots available (<= CS_MAX_SLOTS) */
static int g_entries; /* directory entries in use (presets + catalog slot) */
static uint32_t g_payload; /* first payload offset for g_entries */

static uint8_t g_dirimage[CS_DIR_HDR + CS_DIR_ENTRIES_MAX * CS_ENTRY_BYTES];
static uint8_t g_tx[CS_RECORD_BUF];
static uint8_t g_compact[CS_COMPACT_BUF];

static uint16_t g_ent_off[CS_DIR_ENTRIES_MAX];
static uint16_t g_ent_len[CS_DIR_ENTRIES_MAX];
static uint32_t g_ent_crc[CS_DIR_ENTRIES_MAX];
static uint8_t g_ent_state[CS_DIR_ENTRIES_MAX]; /* 0 empty, 1 used */

/* ---- little-endian helpers ----------------------------------------------------- */

static void put16(uint8_t *b, uint32_t off, uint16_t v)
{
    b[off] = (uint8_t)(v & 0xFFU);
    b[off + 1U] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *b, uint32_t off, uint32_t v)
{
    put16(b, off, (uint16_t)(v & 0xFFFFU));
    put16(b, off + 2U, (uint16_t)(v >> 16));
}

static uint16_t get16(const uint8_t *b, uint32_t off)
{
    return (uint16_t)(b[off] | ((uint16_t)b[off + 1U] << 8));
}

static uint32_t get32(const uint8_t *b, uint32_t off)
{
    return (uint32_t)get16(b, off) | ((uint32_t)get16(b, off + 2U) << 16);
}

static uint32_t crc32_bytes(const void *data, uint32_t bytes)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFU;

    for (uint32_t i = 0U; i < bytes; ++i) {
        crc ^= p[i];
        for (unsigned bit = 0U; bit < 8U; ++bit) {
            crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
        }
    }
    return ~crc;
}

static uint32_t strn_len(const char *s, uint32_t max)
{
    uint32_t n = 0U;

    while (n < max && s[n] != '\0') {
        ++n;
    }
    return n;
}

static bool same_name_ci(const char *a, const char *b)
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

/* ---- directory ----------------------------------------------------------------- */

static uint32_t payload_end(void)
{
    uint32_t end = g_payload;

    for (int i = 0; i < g_entries; ++i) {
        if (g_ent_state[i] == 1U && g_ent_off[i] + g_ent_len[i] > end) {
            end = g_ent_off[i] + g_ent_len[i];
        }
    }
    return end;
}

static int write_directory(void)
{
    uint32_t dir_bytes = CS_DIR_HDR + (uint32_t)g_entries * CS_ENTRY_BYTES;

    memset(g_dirimage, 0, sizeof(g_dirimage));
    put32(g_dirimage, 0U, CS_DIR_MAGIC);
    g_dirimage[4] = CS_FORMAT_VERSION;
    g_dirimage[5] = (uint8_t)g_entries;
    for (int i = 0; i < g_entries; ++i) {
        uint32_t o = CS_DIR_HDR + (uint32_t)i * CS_ENTRY_BYTES;

        put16(g_dirimage, o, g_ent_off[i]);
        put16(g_dirimage, o + 2U, g_ent_len[i]);
        put32(g_dirimage, o + 4U, g_ent_crc[i]);
        g_dirimage[o + 8U] = g_ent_state[i];
        g_dirimage[o + 9U] = CS_FORMAT_VERSION;
    }
    put32(g_dirimage, 12U, crc32_bytes(g_dirimage + CS_DIR_HDR,
                                       (uint32_t)g_entries * CS_ENTRY_BYTES));
    return P->app_store_write(CS_DIR_OFFSET, g_dirimage, dir_bytes);
}

static void directory_clear(void)
{
    memset(g_ent_off, 0, sizeof(g_ent_off));
    memset(g_ent_len, 0, sizeof(g_ent_len));
    memset(g_ent_crc, 0, sizeof(g_ent_crc));
    memset(g_ent_state, 0, sizeof(g_ent_state));
}

static uint32_t payload_start_for(int entries)
{
    return CS_DIR_OFFSET + CS_DIR_HDR + (uint32_t)entries * CS_ENTRY_BYTES;
}

void cs_init(const resona_platform *platform)
{
    int by_size;
    bool blank = true;

    P = platform;
    g_store_size = P->app_store_size();
    g_slots = 0;
    g_entries = 0;
    g_payload = payload_start_for((int)CS_DIR_ENTRIES_MAX);
    directory_clear();
    if (g_store_size < CS_DIR_OFFSET + CS_DIR_HDR + CS_ENTRY_BYTES + 128U) {
        return;
    }
    /* Fallback geometry if no valid directory is adopted below. */
    by_size = (int)((g_store_size - (CS_DIR_OFFSET + CS_DIR_HDR)) / 128U);
    g_entries = by_size > (int)CS_DIR_ENTRIES_MAX ? (int)CS_DIR_ENTRIES_MAX :
                                                    by_size;
    g_slots = g_entries > 0 ? g_entries - 1 : 0; /* last entry reserved */
    if (g_slots > (int)CS_MAX_SLOTS) {
        g_slots = (int)CS_MAX_SLOTS;
    }
    g_payload = payload_start_for(g_entries);
    memset(g_dirimage, 0, sizeof(g_dirimage));
    if (P->app_store_read(CS_DIR_OFFSET, g_dirimage, CS_DIR_HDR) != RESONA_OK) {
        return; /* unreadable this boot: run empty, write nothing */
    }
    for (uint32_t i = 1U; i < CS_DIR_HDR; ++i) {
        if (g_dirimage[i] != g_dirimage[0]) {
            blank = false;
            break;
        }
    }
    if (blank && (g_dirimage[0] == 0x00U || g_dirimage[0] == 0xFFU)) {
        /* Genuinely fresh/erased store: initialize an empty directory. */
        (void)write_directory();
        return;
    }
    if (get32(g_dirimage, 0U) != CS_DIR_MAGIC ||
        g_dirimage[4] != CS_FORMAT_VERSION) {
        /* Damaged or a newer format: never overwrite the on-flash
         * directory from init. Payloads stay recoverable (e.g. via the
         * Web Manager's raw store pages); the first explicit save
         * rewrites the directory. */
        return;
    }
    /* Try each legal entry count (12 pre-catalog, 13 with catalog, 14 with
     * the solo snapshot) and adopt the first whose entries CRC matches the
     * header CRC. The CRC covers only the entries, so a flipped count byte
     * is tolerated: a CRC match at some legal count is the evidence. If
     * none matches, run empty in RAM but leave flash untouched. */
    {
        int candidates[4];
        int ncand = 0;
        int stored_cap = g_dirimage[5];

        if (stored_cap >= (int)CS_MAX_SLOTS &&
            stored_cap <= (int)CS_DIR_ENTRIES_MAX) {
            candidates[ncand++] = stored_cap;
        }
        for (int c = (int)CS_DIR_ENTRIES_MAX; c >= (int)CS_MAX_SLOTS; --c) {
            bool seen = false;

            for (int k = 0; k < ncand; ++k) {
                if (candidates[k] == c) {
                    seen = true;
                }
            }
            if (!seen) {
                candidates[ncand++] = c;
            }
        }
        for (int ci = 0; ci < ncand; ++ci) {
            int c = candidates[ci];
            uint32_t dir_bytes = CS_DIR_HDR + (uint32_t)c * CS_ENTRY_BYTES;

            if (dir_bytes > sizeof(g_dirimage)) {
                continue;
            }
            memset(g_dirimage, 0, sizeof(g_dirimage));
            /* No count-byte check: a flipped count byte must not defeat
             * the CRC match at the true entry count. */
            if (P->app_store_read(CS_DIR_OFFSET, g_dirimage, dir_bytes) != RESONA_OK ||
                get32(g_dirimage, 0U) != CS_DIR_MAGIC ||
                g_dirimage[4] != CS_FORMAT_VERSION ||
                get32(g_dirimage, 12U) != crc32_bytes(g_dirimage + CS_DIR_HDR,
                                                      (uint32_t)c * CS_ENTRY_BYTES)) {
                continue;
            }
            g_entries = c;
            g_slots = (int)CS_MAX_SLOTS;
            g_payload = payload_start_for(g_entries);
            for (int i = 0; i < g_entries; ++i) {
                uint32_t o = CS_DIR_HDR + (uint32_t)i * CS_ENTRY_BYTES;
                uint16_t off = get16(g_dirimage, o);
                uint16_t len = get16(g_dirimage, o + 2U);
                uint8_t state = g_dirimage[o + 8U];
                bool overlap = false;

                if (state != 1U || off < g_payload || len < 12U ||
                    len > CS_RECORD_BUF || (uint32_t)off + len > g_store_size) {
                    continue;
                }
                for (int j = 0; j < i; ++j) {
                    if (g_ent_state[j] == 1U &&
                        off < (uint32_t)g_ent_off[j] + g_ent_len[j] &&
                        (uint32_t)g_ent_off[j] < (uint32_t)off + len) {
                        overlap = true;
                        break;
                    }
                }
                if (overlap) {
                    continue;
                }
                g_ent_off[i] = off;
                g_ent_len[i] = len;
                g_ent_crc[i] = get32(g_dirimage, o + 4U);
                g_ent_state[i] = 1U;
            }
            return;
        }
    }
    /* No candidate CRC matched: a damaged directory. Stay empty in RAM
     * (slots/catalog read as absent) and write nothing to flash. */
}

int cs_slot_count(void)
{
    return g_slots;
}

/* ---- settings (128-byte region, explicit offsets, crc @124) --------------------- */

bool cs_load_settings(cs_settings_t *out)
{
    uint8_t buf[CS_SETTINGS_BYTES];

    if (!out || !g_slots) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    memset(buf, 0, sizeof(buf));
    if (P->app_store_read(0U, buf, sizeof(buf)) != RESONA_OK) {
        return false;
    }
    if (get32(buf, 0U) != CS_SETTINGS_MAGIC || buf[4] != CS_FORMAT_VERSION ||
        get32(buf, 124U) != crc32_bytes(buf, 124U)) {
        return false;
    }
    out->magic = CS_SETTINGS_MAGIC;
    out->version = CS_FORMAT_VERSION;
    out->crc32 = get32(buf, 124U);
    out->active_slot = buf[5];
    out->bypass = buf[6];
    out->enc2_valid = buf[7];
    out->enc2_fx = buf[8];
    out->enc2_param = buf[9];
    out->actions[0] = buf[10];
    out->actions[1] = buf[11];
    out->map_valid = buf[12];
    out->map_kind = buf[13];
    out->map_row = buf[14];
    out->usb_mode = buf[15];
    out->solo_active = buf[16];
    out->solo_entry = get32(buf, 17U);
    out->solo_has_snapshot = buf[21];
    return true;
}

int cs_save_settings(const cs_settings_t *in)
{
    uint8_t buf[CS_SETTINGS_BYTES];

    if (!in || !g_slots) {
        return RESONA_ERR_ARG;
    }
    /* Start from the stored image so reserved/future bytes survive saves
     * made by code that does not know them. */
    memset(buf, 0, sizeof(buf));
    (void)P->app_store_read(0U, buf, sizeof(buf));
    put32(buf, 0U, CS_SETTINGS_MAGIC);
    buf[4] = CS_FORMAT_VERSION;
    buf[5] = in->active_slot;
    buf[6] = in->bypass;
    buf[7] = in->enc2_valid;
    buf[8] = in->enc2_fx;
    buf[9] = in->enc2_param;
    buf[10] = in->actions[0];
    buf[11] = in->actions[1];
    buf[12] = in->map_valid;
    buf[13] = in->map_kind;
    buf[14] = in->map_row;
    buf[15] = in->usb_mode;
    buf[16] = in->solo_active;
    put32(buf, 17U, in->solo_entry);
    buf[21] = in->solo_has_snapshot;
    put32(buf, 124U, crc32_bytes(buf, 124U));
    return P->app_store_write(0U, buf, sizeof(buf));
}

/* ---- generic blob placement (preset slots and the catalog entry) --------------- */

/* Compact: rewrite all payloads back-to-back, then the directory. The
 * target record is copied into the image first (it may live in the same
 * scratch buffer the other reads use). The image is placed past the
 * current payload end when it fits there (so a failed/cut compaction
 * leaves every live payload untouched and the old directory valid);
 * only a nearly-full store falls back to rewriting in place at
 * payload_base, whose power-cut window is then the old behaviour. */
static int save_compacted(int target, const uint8_t *rec, uint32_t rec_len,
                          int entries_total, uint32_t payload_base)
{
    uint16_t off[CS_DIR_ENTRIES_MAX];
    uint16_t len[CS_DIR_ENTRIES_MAX];
    uint32_t crc[CS_DIR_ENTRIES_MAX];
    uint16_t s_off[CS_DIR_ENTRIES_MAX];
    uint16_t s_len[CS_DIR_ENTRIES_MAX];
    uint32_t s_crc[CS_DIR_ENTRIES_MAX];
    uint8_t s_state[CS_DIR_ENTRIES_MAX];
    int s_entries, s_slots;
    uint32_t s_payload;
    uint32_t img = 0U;
    uint32_t dest;
    int rc;

    memset(off, 0, sizeof(off));
    memset(len, 0, sizeof(len));
    memset(crc, 0, sizeof(crc));
    if (rec_len > CS_RECORD_BUF || rec_len > sizeof(g_compact)) {
        return RESONA_ERR_FULL;
    }
    memcpy(g_compact + img, rec, rec_len);
    off[target] = (uint16_t)img; /* relative until dest is chosen */
    len[target] = (uint16_t)rec_len;
    crc[target] = crc32_bytes(g_compact + img, rec_len - 4U);
    img += rec_len;
    for (int i = 0; i < entries_total; ++i) {
        if (i == target || i >= g_entries || g_ent_state[i] != 1U) {
            continue;
        }
        if (P->app_store_read(g_ent_off[i], g_tx, g_ent_len[i]) != RESONA_OK) {
            return RESONA_ERR_STORAGE;
        }
        if (img + g_ent_len[i] > sizeof(g_compact)) {
            return RESONA_ERR_FULL;
        }
        memcpy(g_compact + img, g_tx, g_ent_len[i]);
        off[i] = (uint16_t)img;
        len[i] = g_ent_len[i];
        crc[i] = crc32_bytes(g_compact + img, g_ent_len[i] - 4U);
        img += g_ent_len[i];
    }
    dest = payload_end();
    if (dest < payload_base) {
        dest = payload_base;
    }
    if (dest + img > g_store_size) {
        dest = payload_base;
    }
    if (dest + img > g_store_size) {
        return RESONA_ERR_FULL; /* nothing written yet */
    }
    for (int i = 0; i < entries_total; ++i) {
        if (len[i] != 0U) {
            off[i] = (uint16_t)(dest + off[i]);
        }
    }
    for (uint32_t o = 0U; o < img; o += CS_WRITE_CHUNK) {
        uint32_t n = img - o > CS_WRITE_CHUNK ? CS_WRITE_CHUNK : img - o;

        rc = P->app_store_write(dest + o, g_compact + o, n);
        if (rc != RESONA_OK) {
            return rc; /* RAM directory untouched; flash directory still old */
        }
    }
    memcpy(s_off, g_ent_off, sizeof(s_off));
    memcpy(s_len, g_ent_len, sizeof(s_len));
    memcpy(s_crc, g_ent_crc, sizeof(s_crc));
    memcpy(s_state, g_ent_state, sizeof(s_state));
    s_entries = g_entries;
    s_slots = g_slots;
    s_payload = g_payload;
    for (int i = 0; i < entries_total; ++i) {
        g_ent_off[i] = off[i];
        g_ent_len[i] = len[i];
        g_ent_crc[i] = crc[i];
        g_ent_state[i] = len[i] != 0U ? 1U : 0U;
    }
    g_entries = entries_total;
    g_payload = payload_base;
    if (g_slots > g_entries) {
        g_slots = g_entries;
    }
    rc = write_directory();
    if (rc != RESONA_OK) {
        /* Roll the RAM directory back so it matches the on-flash one. */
        memcpy(g_ent_off, s_off, sizeof(s_off));
        memcpy(g_ent_len, s_len, sizeof(s_len));
        memcpy(g_ent_crc, s_crc, sizeof(s_crc));
        memcpy(g_ent_state, s_state, sizeof(s_state));
        g_entries = s_entries;
        g_slots = s_slots;
        g_payload = s_payload;
    }
    return rc;
}

/* Place rec (in g_tx) at directory entry idx and commit via the directory. */
static int save_blob(int idx, uint32_t len)
{
    uint32_t crc = crc32_bytes(g_tx, len - 4U); /* matches the record's crc field */
    int rc;

    if (idx >= g_entries) {
        /* First save at a new directory entry (the catalog on a 12-entry
         * store, the solo snapshot afterwards): expand the directory to
         * the maximum by compacting payloads to the new base. */
        return save_compacted(idx, g_tx, len, (int)CS_DIR_ENTRIES_MAX,
                              payload_start_for((int)CS_DIR_ENTRIES_MAX));
    }
    if (g_ent_state[idx] == 1U && len <= g_ent_len[idx]) {
        uint16_t s_len = g_ent_len[idx];
        uint32_t s_crc = g_ent_crc[idx];

        rc = P->app_store_write(g_ent_off[idx], g_tx, len);
        if (rc != RESONA_OK) {
            return rc;
        }
        g_ent_len[idx] = (uint16_t)len;
        g_ent_crc[idx] = crc;
        rc = write_directory();
        if (rc != RESONA_OK) {
            g_ent_len[idx] = s_len;
            g_ent_crc[idx] = s_crc;
        }
        return rc;
    }
    if (payload_end() + len <= g_store_size) {
        uint32_t off = payload_end();
        uint16_t s_off = g_ent_off[idx];
        uint16_t s_len = g_ent_len[idx];
        uint32_t s_crc = g_ent_crc[idx];
        uint8_t s_state = g_ent_state[idx];

        rc = P->app_store_write(off, g_tx, len);
        if (rc != RESONA_OK) {
            return rc;
        }
        g_ent_off[idx] = (uint16_t)off;
        g_ent_len[idx] = (uint16_t)len;
        g_ent_crc[idx] = crc;
        g_ent_state[idx] = 1U;
        rc = write_directory();
        if (rc != RESONA_OK) {
            g_ent_off[idx] = s_off;
            g_ent_len[idx] = s_len;
            g_ent_crc[idx] = s_crc;
            g_ent_state[idx] = s_state;
        }
        return rc;
    }
    return save_compacted(idx, g_tx, len, g_entries, g_payload);
}

/* ---- preset slot records ------------------------------------------------------- */

static bool serialize_slot(const cs_slot_t *in, uint8_t *buf, uint32_t cap,
                           uint32_t *out_len)
{
    uint32_t count = in->count > CG_MAX_FX ? CG_MAX_FX : in->count;
    uint32_t name_len = 0U;
    uint32_t pos;

    while (name_len < 15U && in->name[name_len] != '\0') {
        ++name_len;
    }
    if (10U + name_len + 4U > cap) {
        return false;
    }
    memset(buf, 0, 10U + name_len);
    put32(buf, 0U, CS_SLOT_MAGIC);
    buf[4] = CS_FORMAT_VERSION;
    buf[5] = (uint8_t)count;
    buf[6] = in->bypass;
    buf[7] = (uint8_t)name_len;
    memcpy(buf + 10U, in->name, name_len);
    pos = 10U + name_len;
    for (uint32_t e = 0U; e < count; ++e) {
        const cs_fx_record_t *r = &in->fx[e];
        uint32_t start = pos;
        uint32_t pc = r->param_count > CG_MAX_PARAMS ? CG_MAX_PARAMS : r->param_count;

        if (pos + 8U > cap) {
            return false;
        }
        pos += 2U; /* rec_len placeholder */
        buf[pos++] = r->kind;
        buf[pos++] = r->engine;
        buf[pos++] = r->variant;
        buf[pos++] = r->enabled;
        buf[pos++] = r->model;
        buf[pos++] = (uint8_t)pc; /* header byte matches the params written */
        /* Always emit the pack section for packs (id_len may be 0): the
         * parser expects it whenever a pack record has bytes remaining,
         * and an empty id must not let it swallow the param bytes. */
        if (r->kind == FX_KIND_PACK) {
            uint32_t id_len = 0U;

            while (id_len < CG_PACK_ID_BYTES && r->pack_id[id_len] != '\0') {
                ++id_len;
            }
            if (pos + 1U + id_len + 4U > cap) {
                return false;
            }
            buf[pos++] = (uint8_t)id_len;
            memcpy(buf + pos, r->pack_id, id_len);
            pos += id_len;
            put32(buf, pos, r->pack_crc32);
            pos += 4U;
        }
        if (pos + pc * 2U > cap) {
            return false;
        }
        for (uint32_t p = 0U; p < pc; ++p) {
            put16(buf, pos, r->q[p]);
            pos += 2U;
        }
        put16(buf, start, (uint16_t)(pos - start));
    }
    {
        /* Optional scenes section ('RSC1', SCENES-SPEC.md §4): per effect,
         * the union of parameters (plus enabled) that differ from the base
         * in any present scene, then dense absolute values per scene in
         * union order. Omitted entirely when no optional scene exists. */
        uint32_t mask = 0U;

        for (uint32_t s = 0U; s < CS_SCENE_COUNT; ++s) {
            if (in->scene_present[s]) {
                mask |= 1U << s;
            }
        }
        if (mask != 0U) {
            uint8_t ufx[CG_MAX_FX];
            uint8_t uflags[CG_MAX_FX];
            uint8_t un[CG_MAX_FX];
            uint8_t uidx[CG_MAX_FX][CG_MAX_PARAMS];
            uint32_t ucnt = 0U;
            uint32_t sec_start = pos;

            for (uint32_t e = 0U; e < count; ++e) {
                const cs_fx_record_t *r = &in->fx[e];
                uint32_t pc = r->param_count > CG_MAX_PARAMS ? CG_MAX_PARAMS :
                              r->param_count;
                uint32_t n = 0U;
                uint32_t en = 0U;

                for (uint32_t s = 0U; s < CS_SCENE_COUNT; ++s) {
                    if (in->scene_present[s] &&
                        (in->scene_enabled[s][e] != 0U) != (r->enabled != 0U)) {
                        en = 1U;
                    }
                }
                for (uint32_t p = 0U; p < pc; ++p) {
                    for (uint32_t s = 0U; s < CS_SCENE_COUNT; ++s) {
                        if (in->scene_present[s] &&
                            in->scene_q[s][e][p] != r->q[p]) {
                            uidx[ucnt][n++] = (uint8_t)p;
                            break;
                        }
                    }
                }
                if (en != 0U || n != 0U) {
                    ufx[ucnt] = (uint8_t)e;
                    uflags[ucnt] = (uint8_t)en;
                    un[ucnt] = (uint8_t)n;
                    ++ucnt;
                }
            }
            if (pos + 10U > cap) {
                return false;
            }
            put32(buf, pos, CS_SCENE_MAGIC);
            put16(buf, pos + 4U, 0U); /* section_len placeholder */
            buf[pos + 6U] = 1U; /* section version */
            buf[pos + 7U] = (uint8_t)mask;
            buf[pos + 8U] = (uint8_t)ucnt;
            buf[pos + 9U] = 0U;
            pos += 10U;
            for (uint32_t u = 0U; u < ucnt; ++u) {
                if (pos + 3U + un[u] > cap) {
                    return false;
                }
                buf[pos++] = ufx[u];
                buf[pos++] = uflags[u];
                buf[pos++] = un[u];
                memcpy(buf + pos, uidx[u], un[u]);
                pos += un[u];
            }
            for (uint32_t s = 0U; s < CS_SCENE_COUNT; ++s) {
                uint32_t slen = 3U;

                if (!in->scene_present[s]) {
                    continue;
                }
                for (uint32_t u = 0U; u < ucnt; ++u) {
                    slen += (uflags[u] & 1U) + 2U * un[u];
                }
                if (pos + slen + 4U > cap) {
                    return false;
                }
                put16(buf, pos, (uint16_t)slen);
                buf[pos + 2U] = (uint8_t)(s + 2U);
                pos += 3U;
                for (uint32_t u = 0U; u < ucnt; ++u) {
                    uint32_t e = ufx[u];

                    if (uflags[u] & 1U) {
                        buf[pos++] = in->scene_enabled[s][e] ? 1U : 0U;
                    }
                    for (uint32_t j = 0U; j < un[u]; ++j) {
                        put16(buf, pos, in->scene_q[s][e][uidx[u][j]]);
                        pos += 2U;
                    }
                }
            }
            put16(buf, sec_start + 4U, (uint16_t)(pos - sec_start));
        }
    }
    if (pos + 4U > cap) {
        return false;
    }
    put16(buf, 8U, (uint16_t)(pos + 4U));
    put32(buf, pos, crc32_bytes(buf, pos));
    *out_len = pos + 4U;
    return true;
}

static bool parse_slot(const uint8_t *buf, uint32_t len, cs_slot_t *out)
{
    uint32_t count;
    uint32_t name_len;
    uint32_t pos;
    uint32_t end;
    uint32_t parsed = 0U;

    if (len < 14U || get32(buf, 0U) != CS_SLOT_MAGIC ||
        buf[4] != CS_FORMAT_VERSION || get16(buf, 8U) != len ||
        get32(buf, len - 4U) != crc32_bytes(buf, len - 4U)) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->magic = CS_SLOT_MAGIC;
    out->version = CS_FORMAT_VERSION;
    out->crc32 = get32(buf, len - 4U);
    count = buf[5] > CG_MAX_FX ? CG_MAX_FX : buf[5];
    out->count = (uint8_t)count;
    out->bypass = buf[6];
    name_len = buf[7];
    if (name_len > 15U || 10U + name_len > len - 4U) {
        return false;
    }
    memcpy(out->name, buf + 10U, name_len);
    out->name[name_len] = '\0';
    pos = 10U + name_len;
    end = len - 4U;
    while (parsed < count && pos + 8U <= end) {
        uint32_t rec_len = get16(buf, pos);
        cs_fx_record_t *r;
        uint32_t o;

        if (rec_len < 8U || pos + rec_len > end) {
            break;
        }
        r = &out->fx[parsed];
        r->kind = buf[pos + 2U];
        r->engine = buf[pos + 3U];
        r->variant = buf[pos + 4U];
        r->enabled = buf[pos + 5U];
        r->model = buf[pos + 6U];
        r->param_count = buf[pos + 7U];
        o = pos + 8U;
        if (r->kind == FX_KIND_PACK && o < pos + rec_len) {
            uint32_t id_len = buf[o++];
            uint32_t avail = pos + rec_len - o;

            if (id_len > CG_PACK_ID_BYTES || id_len > avail) {
                break; /* reject rather than misalign the record stream */
            }
            memcpy(r->pack_id, buf + o, id_len);
            r->pack_id[id_len] = '\0';
            o += id_len;
            if (o + 4U <= pos + rec_len) {
                r->pack_crc32 = get32(buf, o);
                o += 4U;
            }
        }
        {
            uint32_t avail = (pos + rec_len - o) / 2U;
            uint32_t pc = r->param_count > CG_MAX_PARAMS ? CG_MAX_PARAMS :
                          r->param_count;

            if (pc > avail) {
                pc = avail;
            }
            for (uint32_t p = 0U; p < pc; ++p) {
                r->q[p] = get16(buf, o + p * 2U);
            }
            r->param_count = (uint8_t)pc;
        }
        pos += rec_len;
        ++parsed;
    }
    out->count = (uint8_t)parsed;
    if ((count == 0U || parsed == count) && pos + 10U <= end &&
        get32(buf, pos) == CS_SCENE_MAGIC) {
        /* Optional scenes section (SCENES-SPEC.md §4). Validated fully
         * before anything is committed; on any inconsistency the section
         * is ignored and the base preset stands with no optional scenes. */
        uint32_t sec_len = get16(buf, pos + 4U);
        uint32_t mask = buf[pos + 7U];
        uint32_t ucnt = buf[pos + 8U];
        uint32_t sec_end = pos + sec_len;
        uint32_t dense_len = 3U;
        uint8_t ufx[CG_MAX_FX];
        uint8_t uflags[CG_MAX_FX];
        uint8_t un[CG_MAX_FX];
        uint8_t uidx[CG_MAX_FX][CG_MAX_PARAMS];
        uint32_t u = pos + 10U;
        uint32_t prev_fx = 0U;
        bool ok = buf[pos + 6U] == 1U && buf[pos + 9U] == 0U && mask != 0U &&
                  (mask & 0xF0U) == 0U && ucnt <= CG_MAX_FX && sec_len >= 10U &&
                  sec_end == end;

        for (uint32_t ui = 0U; ok && ui < ucnt; ++ui) {
            uint32_t fx;
            uint32_t flags;
            uint32_t n;
            uint32_t prev_p = 0U;

            if (u + 3U > sec_end) {
                ok = false;
                break;
            }
            fx = buf[u];
            flags = buf[u + 1U];
            n = buf[u + 2U];
            if (fx >= parsed || (ui != 0U && fx <= prev_fx) ||
                (flags & ~1U) != 0U || n > CG_MAX_PARAMS ||
                u + 3U + n > sec_end) {
                ok = false;
                break;
            }
            for (uint32_t j = 0U; j < n; ++j) {
                uint32_t p = buf[u + 3U + j];

                if (p >= out->fx[fx].param_count || (j != 0U && p <= prev_p)) {
                    ok = false;
                    break;
                }
                uidx[ui][j] = (uint8_t)p;
                prev_p = p;
            }
            if (!ok) {
                break;
            }
            ufx[ui] = (uint8_t)fx;
            uflags[ui] = (uint8_t)flags;
            un[ui] = (uint8_t)n;
            dense_len += (flags & 1U) + 2U * n;
            prev_fx = fx;
            u += 3U + n;
        }
        {
            uint32_t w = u;

            for (uint32_t s = 0U; ok && s < CS_SCENE_COUNT; ++s) {
                uint32_t cur;

                if ((mask & (1U << s)) == 0U) {
                    continue;
                }
                if (w + dense_len > sec_end || get16(buf, w) != dense_len ||
                    buf[w + 2U] != (uint8_t)(s + 2U)) {
                    ok = false;
                    break;
                }
                cur = w + 3U;
                for (uint32_t ui = 0U; ui < ucnt; ++ui) {
                    if (uflags[ui] & 1U) {
                        if (buf[cur] > 1U) {
                            ok = false;
                            break;
                        }
                        ++cur;
                    }
                    cur += 2U * un[ui];
                }
                if (!ok || cur != w + dense_len) {
                    ok = false;
                    break;
                }
                w += dense_len;
            }
            if (ok && w != sec_end) {
                ok = false;
            }
        }
        if (ok) {
            uint32_t w = u;

            for (uint32_t s = 0U; s < CS_SCENE_COUNT; ++s) {
                if ((mask & (1U << s)) == 0U) {
                    continue;
                }
                out->scene_present[s] = 1U;
                for (uint32_t e = 0U; e < parsed; ++e) {
                    out->scene_enabled[s][e] = out->fx[e].enabled ? 1U : 0U;
                    for (uint32_t p = 0U; p < out->fx[e].param_count; ++p) {
                        out->scene_q[s][e][p] = out->fx[e].q[p];
                    }
                }
            }
            for (uint32_t s = 0U; s < CS_SCENE_COUNT; ++s) {
                if ((mask & (1U << s)) == 0U) {
                    continue;
                }
                w += 3U;
                for (uint32_t ui = 0U; ui < ucnt; ++ui) {
                    uint32_t e = ufx[ui];

                    if (uflags[ui] & 1U) {
                        out->scene_enabled[s][e] = buf[w++];
                    }
                    for (uint32_t j = 0; j < un[ui]; ++j) {
                        out->scene_q[s][e][uidx[ui][j]] = get16(buf, w);
                        w += 2U;
                    }
                }
            }
        }
    }
    return count == 0U || parsed == count;
}

bool cs_load_slot(int slot, cs_slot_t *out)
{
    uint32_t len;

    if (!out || slot < 0 || slot >= g_slots || g_ent_state[slot] != 1U) {
        return false;
    }
    len = g_ent_len[slot];
    if (len > CS_RECORD_BUF ||
        P->app_store_read(g_ent_off[slot], g_tx, len) != RESONA_OK) {
        return false;
    }
    if (!parse_slot(g_tx, len, out)) {
        return false;
    }
    return out->crc32 == g_ent_crc[slot];
}

int cs_save_slot(int slot, const cs_slot_t *in)
{
    uint32_t len;

    if (!in || slot < 0 || slot >= g_slots) {
        return RESONA_ERR_ARG;
    }
    if (!serialize_slot(in, g_tx, sizeof(g_tx), &len)) {
        return RESONA_ERR_FULL;
    }
    return save_blob(slot, len);
}

/* ---- solo snapshot (saved before a reboot-solo launch, applied once on
 * return so the live chain survives the power cycle through reboot) ------ */

int cs_save_snapshot(const cs_slot_t *in)
{
    uint32_t len;

    if (!in) {
        return RESONA_ERR_ARG;
    }
    if (!serialize_slot(in, g_tx, sizeof(g_tx), &len)) {
        return RESONA_ERR_FULL;
    }
    return save_blob((int)CS_SNAPSHOT_IDX, len);
}

bool cs_load_snapshot(cs_slot_t *out)
{
    uint32_t len;

    if (!out || (int)CS_SNAPSHOT_IDX >= g_entries ||
        g_ent_state[CS_SNAPSHOT_IDX] != 1U) {
        return false;
    }
    len = g_ent_len[CS_SNAPSHOT_IDX];
    if (len > CS_RECORD_BUF ||
        P->app_store_read(g_ent_off[CS_SNAPSHOT_IDX], g_tx, len) != RESONA_OK) {
        return false;
    }
    if (!parse_slot(g_tx, len, out)) {
        return false;
    }
    return out->crc32 == g_ent_crc[CS_SNAPSHOT_IDX];
}

/* ---- user catalog blob --------------------------------------------------------- */

static bool catalog_id_valid(const char *id, uint32_t len)
{
    bool dotted = false;

    /* Reverse-DNS form: at least "a.b", no leading/trailing dot, no "..". */
    if (len < 3U || len > CG_PACK_ID_BYTES || id[0] == '.' ||
        id[len - 1U] == '.') {
        return false;
    }
    for (uint32_t i = 0U; i < len; ++i) {
        char c = id[i];

        if (c == '.') {
            if (i > 0U && id[i - 1U] == '.') {
                return false;
            }
            dotted = true;
        } else if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                     (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return false;
        }
    }
    return dotted;
}

int cs_load_user_catalog(cs_catalog_entry_t *out, int max_out)
{
    uint32_t len;
    uint32_t pos;
    uint32_t end;
    int n = 0;

    if (!out || max_out <= 0 || g_entries <= (int)CS_MAX_SLOTS ||
        g_ent_state[CS_CATALOG_IDX] != 1U) {
        return 0;
    }
    len = g_ent_len[CS_CATALOG_IDX];
    if (len < 12U || len > CS_RECORD_BUF ||
        P->app_store_read(g_ent_off[CS_CATALOG_IDX], g_tx, len) != RESONA_OK ||
        get32(g_tx, 0U) != CS_CATALOG_MAGIC || g_tx[4] != 1U ||
        get32(g_tx, len - 4U) != crc32_bytes(g_tx, len - 4U) ||
        get32(g_tx, len - 4U) != g_ent_crc[CS_CATALOG_IDX]) {
        return 0;
    }
    memset(out, 0, (size_t)max_out * sizeof(out[0]));
    pos = 8U;
    end = len - 4U;
    /* Strict: any malformed entry invalidates the whole blob (the header
     * documents 0 = invalid), rather than silently keeping a prefix. */
    while (n < max_out && pos < end) {
        uint32_t nl = g_tx[pos++];
        uint32_t il;
        bool bad_name = false;

        if (nl == 0U || nl > 23U || pos + nl + 1U > end) {
            return 0;
        }
        for (uint32_t c = 0U; c < nl; ++c) {
            if (g_tx[pos + c] < 0x20U || g_tx[pos + c] >= 0x7FU) {
                bad_name = true;
            }
        }
        if (bad_name) {
            return 0;
        }
        memcpy(out[n].name, g_tx + pos, nl);
        out[n].name[nl] = '\0';
        pos += nl;
        il = g_tx[pos++];
        if (il == 0U || il > CG_PACK_ID_BYTES || pos + il > end) {
            return 0;
        }
        memcpy(out[n].id, g_tx + pos, il);
        out[n].id[il] = '\0';
        pos += il;
        if (!catalog_id_valid(out[n].id, il)) {
            return 0;
        }
        ++n;
    }
    if (pos != end) {
        return n == max_out ? n : 0; /* buffer full: prefix is all we can hold */
    }
    if (g_tx[5] != (uint8_t)n) {
        return 0;
    }
    return n;
}

int cs_save_user_catalog(const cs_catalog_entry_t *entries, int count)
{
    uint32_t pos;

    if (count < 0 || count > (int)CS_USER_CATALOG_MAX || (count > 0 && !entries)) {
        return RESONA_ERR_ARG;
    }
    if (g_entries < (int)CS_MAX_SLOTS || !g_slots) {
        return RESONA_ERR_FULL; /* no room for the catalog directory entry */
    }
    for (int i = 0; i < count; ++i) {
        uint32_t nl = strn_len(entries[i].name, sizeof(entries[i].name));
        uint32_t il = strn_len(entries[i].id, sizeof(entries[i].id));

        if (nl == 0U || nl > 23U || !catalog_id_valid(entries[i].id, il)) {
            return RESONA_ERR_ARG;
        }
        for (int j = 0; j < i; ++j) {
            if (same_name_ci(entries[i].name, entries[j].name)) {
                return RESONA_ERR_ARG;
            }
        }
        for (uint32_t c = 0U; c < nl; ++c) {
            uint8_t ch = (uint8_t)entries[i].name[c];

            if (ch < 0x20U || ch >= 0x7FU) {
                return RESONA_ERR_ARG;
            }
        }
    }
    memset(g_tx, 0, 8U);
    put32(g_tx, 0U, CS_CATALOG_MAGIC);
    g_tx[4] = 1U;
    g_tx[5] = (uint8_t)count;
    pos = 8U;
    for (int i = 0; i < count; ++i) {
        uint32_t nl = strn_len(entries[i].name, sizeof(entries[i].name));
        uint32_t il = strn_len(entries[i].id, sizeof(entries[i].id));

        if (pos + 2U + nl + il > sizeof(g_tx) - 4U) {
            return RESONA_ERR_FULL;
        }
        g_tx[pos++] = (uint8_t)nl;
        memcpy(g_tx + pos, entries[i].name, nl);
        pos += nl;
        g_tx[pos++] = (uint8_t)il;
        memcpy(g_tx + pos, entries[i].id, il);
        pos += il;
    }
    put32(g_tx, pos, crc32_bytes(g_tx, pos));
    return save_blob((int)CS_CATALOG_IDX, pos + 4U);
}
