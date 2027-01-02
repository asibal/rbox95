/* RBOX95 App-owned settings and preset slots. GPL-3.0 licensed.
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
#define CS_EXT_IDX      CS_SNAPSHOT_IDX
/* Serialization buffer cap for slot/catalog/ext records. 2080 leaves room
 * for a maximum-size old RCS1 slot (2048 bytes) converted to the RCS2
 * envelope (which adds the section header(s), up to 11 bytes). */
#define CS_RECORD_BUF   2080U
#define CS_COMPACT_BUF  (4096U - (CS_DIR_OFFSET + CS_DIR_HDR + CS_MAX_SLOTS * CS_ENTRY_BYTES))
#define CS_WRITE_CHUNK  256U

static const resona_platform *P;
static uint32_t g_store_size;
static int g_slots;   /* preset slots available (<= CS_MAX_SLOTS) */
static int g_entries; /* directory entries in use (presets + catalog slot) */
static uint32_t g_payload; /* first payload offset for g_entries */

static uint8_t g_dirimage[CS_DIR_HDR + CS_DIR_ENTRIES_MAX * CS_ENTRY_BYTES];

/* Last settings image queued by cs_save_settings, used as the reserved-bytes
 * base instead of re-reading flash on every save. All known fields are
 * overwritten from the caller's struct on each save, so the cache only ever
 * carries the reserved/future bytes forward. Invalidated by cs_init (a raw
 * store import re-reads flash underneath us). */
static uint8_t g_settings_image[CS_SETTINGS_BYTES];
static bool g_settings_image_valid;
static uint8_t g_tx[CS_RECORD_BUF];
static uint8_t g_compact[CS_COMPACT_BUF];
/* Previous payload bytes kept while a transaction overwrites a slot in place
 * or compacts over the old payload area, so a failed payload or directory
 * write can roll the old bytes back and leave the pre-job directory valid.
 * One transaction executes at a time. */
static uint8_t g_restore_buf[CS_COMPACT_BUF];
static uint32_t g_restore_len;
static uint32_t g_restore_off;
static uint32_t g_restore_pos;
static bool g_restore_valid;

static uint16_t g_ent_off[CS_DIR_ENTRIES_MAX];
static uint16_t g_ent_len[CS_DIR_ENTRIES_MAX];
static uint32_t g_ent_crc[CS_DIR_ENTRIES_MAX];
static uint8_t g_ent_state[CS_DIR_ENTRIES_MAX]; /* 0 empty, 1 used */
/* Outcome of the newest completed queued slot write per directory entry:
 * CS_SLOT_SAVE_OK / CS_SLOT_SAVE_FAILED, or CS_SLOT_SAVE_PENDING (queued or
 * no write yet). Read by the temporary migration module to know whether a
 * queued conversion actually committed before clearing its pending bit. */
static int8_t g_ent_save_result[CS_DIR_ENTRIES_MAX];

/* Feature extensions currently compiled in (see cs_register_extension). The
 * list survives cs_init: it describes this build, not the store contents. */
#define CS_EXT_SUPPORTED_MAX 4U
static uint32_t g_ext_supported[CS_EXT_SUPPORTED_MAX];
static int g_ext_supported_count;

void cs_register_extension(uint32_t feature_magic)
{
    for (int i = 0; i < g_ext_supported_count; ++i) {
        if (g_ext_supported[i] == feature_magic) {
            return;
        }
    }
    if (g_ext_supported_count < (int)CS_EXT_SUPPORTED_MAX) {
        g_ext_supported[g_ext_supported_count++] = feature_magic;
    }
}

static bool extension_supported(uint32_t feature_magic)
{
    for (int i = 0; i < g_ext_supported_count; ++i) {
        if (g_ext_supported[i] == feature_magic) {
            return true;
        }
    }
    return false;
}

/* ---- stepped store writes ------------------------------------------------------
 *
 * One app_store_write takes ~100 ms on the device (a power-safe flash
 * sector rewrite), but an event/frame call may use only 200 ms of CPU:
 * a preset save written synchronously in the caller's event (payload +
 * directory + settings = 3 writes) therefore stops the App with
 * "event stopped: time limit" — the App Crashed screen on SAVE.
 *
 * Every cs_save_* below instead validates and serializes synchronously,
 * queues the record, and cs_pump() (driven by a periodic timer event in
 * chain.c) performs ONE write step per call. Write order is unchanged
 * (payloads first, directory last as the commit point), only spread
 * across events. The RAM directory is committed only after the queued
 * directory write lands, so loads during a job keep reading the pre-job
 * flash state, whose record CRCs reject any torn in-place payload.
 * Flash write failures are logged and the transaction dropped (the
 * on-flash directory still matches RAM); all validation errors
 * (ERR_ARG/ERR_FULL) are still returned synchronously at queue time. */
#define CS_TXN_QUEUE 4

enum { TXN_FREE = 0, TXN_SLOT, TXN_SETTINGS };
enum { PH_PREP = 0, PH_PAYLOAD, PH_DIR, PH_SETTINGS, PH_RESTORE };

typedef struct {
    uint8_t kind; /* TXN_* */
    uint8_t phase; /* PH_* */
    int idx; /* TXN_SLOT: directory entry */
    uint32_t len; /* TXN_SLOT: serialized record length */
    uint8_t rec[CS_RECORD_BUF];
    uint8_t settings[CS_SETTINGS_BYTES];
    uint32_t dest; /* payload write offset (compaction base) */
    uint32_t img_len; /* compaction image length; 0 = single payload write */
    uint32_t img_pos; /* compaction bytes written so far */
    /* Pending directory, committed to g_ent_* once PH_DIR lands. */
    uint16_t p_off[CS_DIR_ENTRIES_MAX];
    uint16_t p_len[CS_DIR_ENTRIES_MAX];
    uint32_t p_crc[CS_DIR_ENTRIES_MAX];
    uint8_t p_state[CS_DIR_ENTRIES_MAX];
    int p_entries;
    uint32_t p_payload;
} cs_txn_t;

static cs_txn_t g_txns[CS_TXN_QUEUE];
static int g_txn_count; /* g_txns[0..g_txn_count-1] valid; [0] is current */

bool cs_store_busy(void)
{
    return g_txn_count > 0;
}

int cs_slot_save_result(int slot)
{
    if (slot < 0 || slot >= (int)CS_DIR_ENTRIES_MAX) {
        return CS_SLOT_SAVE_FAILED;
    }
    return (int)g_ent_save_result[slot];
}

static void slot_result_set(int idx, int result)
{
    if (idx >= 0 && idx < (int)CS_DIR_ENTRIES_MAX) {
        g_ent_save_result[idx] = (int8_t)result;
    }
}

static void cs_log_fail(const char *what, int rc)
{
    char line[64];

    if (P) {
        snprintf(line, sizeof(line), "store: %s failed (%d)", what, rc);
        P->log(line);
    }
}

static cs_txn_t *txn_enqueue_slot(int idx);
static bool txn_enqueue_settings(const uint8_t *image);
static void txn_prune_unsupported_extensions(void);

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

static uint32_t build_directory_image(const uint16_t *off, const uint16_t *len,
                                      const uint32_t *crc, const uint8_t *state,
                                      int entries)
{
    uint32_t dir_bytes = CS_DIR_HDR + (uint32_t)entries * CS_ENTRY_BYTES;

    memset(g_dirimage, 0, sizeof(g_dirimage));
    put32(g_dirimage, 0U, CS_DIR_MAGIC);
    g_dirimage[4] = CS_DIR_VERSION;
    g_dirimage[5] = (uint8_t)entries;
    for (int i = 0; i < entries; ++i) {
        uint32_t o = CS_DIR_HDR + (uint32_t)i * CS_ENTRY_BYTES;

        put16(g_dirimage, o, off[i]);
        put16(g_dirimage, o + 2U, len[i]);
        put32(g_dirimage, o + 4U, crc[i]);
        g_dirimage[o + 8U] = state[i];
        g_dirimage[o + 9U] = CS_DIR_VERSION;
    }
    put32(g_dirimage, 12U, crc32_bytes(g_dirimage + CS_DIR_HDR,
                                       (uint32_t)entries * CS_ENTRY_BYTES));
    return dir_bytes;
}

/* Synchronous directory write, for cs_init only (init has a 2 s budget,
 * and a blank-store init writes exactly this one record). */
static int write_directory(void)
{
    uint32_t dir_bytes = build_directory_image(g_ent_off, g_ent_len, g_ent_crc,
                                               g_ent_state, g_entries);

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
    memset(g_txns, 0, sizeof(g_txns));
    g_txn_count = 0; /* (re-)init drops any queued writes: RAM state is
                      * reloaded from flash below */
    memset(g_ent_save_result, 0, sizeof(g_ent_save_result));
    g_restore_valid = false;
    g_settings_image_valid = false;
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
        g_dirimage[4] != CS_DIR_VERSION) {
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
                g_dirimage[4] != CS_DIR_VERSION ||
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
    if (get32(buf, 0U) != CS_SETTINGS_MAGIC || buf[4] != CS_SETTINGS_VERSION ||
        get32(buf, 124U) != crc32_bytes(buf, 124U)) {
        return false;
    }
    out->magic = CS_SETTINGS_MAGIC;
    out->version = CS_SETTINGS_VERSION;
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
     * made by code that does not know them (cached after the first save). */
    if (g_settings_image_valid) {
        memcpy(buf, g_settings_image, sizeof(buf));
    } else {
        memset(buf, 0, sizeof(buf));
        (void)P->app_store_read(0U, buf, sizeof(buf));
    }
    put32(buf, 0U, CS_SETTINGS_MAGIC);
    buf[4] = CS_SETTINGS_VERSION;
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
    /* Queued, not written here: the caller may already have a slot save
     * in flight in this same event (save_current_preset), and batching
     * the writes would exceed the 200 ms event budget (see CS_TXN_*). */
    {
        int rc = txn_enqueue_settings(buf) ? RESONA_OK : RESONA_ERR_BUSY;

        if (rc == RESONA_OK) {
            memcpy(g_settings_image, buf, sizeof(buf));
            g_settings_image_valid = true;
            txn_prune_unsupported_extensions();
        }
        return rc;
    }
}

/* ---- generic blob placement (preset slots and the catalog entry) --------------- */

/* Placement is decided when a queued slot transaction starts executing
 * (PH_PREP in cs_pump), against the directory state left by earlier
 * transactions: overwrite in place when that entry's record fits,
 * append at the payload end when there is room, else compact. The
 * target record lives in the transaction, so compaction preparation
 * (reads into the g_tx scratch, image in g_compact) cannot clobber it. */

static void txn_pop(void)
{
    if (g_txn_count > 1) {
        memmove(&g_txns[0], &g_txns[1],
                (size_t)(g_txn_count - 1) * sizeof(g_txns[0]));
    }
    if (g_txn_count > 0) {
        --g_txn_count;
        memset(&g_txns[g_txn_count], 0, sizeof(g_txns[0]));
    }
}

static void txn_end_slot(cs_txn_t *t, int result)
{
    slot_result_set(t->idx, result);
    g_restore_valid = false;
    txn_pop();
}

static cs_txn_t *txn_enqueue_slot(int idx)
{
    /* Coalesce into an already-queued (not yet executing) save of the
     * same entry: the newest record wins, the older one never lands. */
    for (int i = 1; i < g_txn_count; ++i) {
        if (g_txns[i].kind == TXN_SLOT && g_txns[i].idx == idx) {
            slot_result_set(idx, CS_SLOT_SAVE_PENDING);
            return &g_txns[i];
        }
    }
    if (g_txn_count >= CS_TXN_QUEUE) {
        return NULL;
    }
    cs_txn_t *t = &g_txns[g_txn_count++];

    memset(t, 0, sizeof(*t));
    t->kind = TXN_SLOT;
    t->phase = PH_PREP;
    t->idx = idx;
    slot_result_set(idx, CS_SLOT_SAVE_PENDING);
    return t;
}

static bool txn_enqueue_settings(const uint8_t *image)
{
    /* Settings images are full snapshots: keep only the newest pending
     * one (an executing settings transaction has not written yet — its
     * single write is atomic within one pump call). */
    for (int i = 0; i < g_txn_count; ++i) {
        if (g_txns[i].kind == TXN_SETTINGS) {
            memcpy(g_txns[i].settings, image, CS_SETTINGS_BYTES);
            return true;
        }
    }
    if (g_txn_count >= CS_TXN_QUEUE) {
        return false;
    }
    cs_txn_t *t = &g_txns[g_txn_count++];

    memset(t, 0, sizeof(*t));
    t->kind = TXN_SETTINGS;
    t->phase = PH_SETTINGS;
    memcpy(t->settings, image, CS_SETTINGS_BYTES);
    return true;
}

/* Compact: rewrite all payloads back-to-back into g_compact, then (in
 * later pump steps) write the image and the directory. The image is
 * placed past the current payload end when it fits there (so a failed/
 * cut compaction leaves every live payload untouched and the old
 * directory valid); only a nearly-full store falls back to rewriting
 * in place at payload_base, whose power-cut window is then the old
 * behaviour. Preparation failure is logged; the caller was already
 * told the save was queued, and no flash byte has been written yet. */
static bool txn_prep_compact(cs_txn_t *t, int entries_total,
                             uint32_t payload_base)
{
    uint32_t img = 0U;
    uint32_t dest;
    int target = t->idx;

    memset(t->p_off, 0, sizeof(t->p_off));
    memset(t->p_len, 0, sizeof(t->p_len));
    memset(t->p_crc, 0, sizeof(t->p_crc));
    memset(t->p_state, 0, sizeof(t->p_state));
    if (t->len > CS_RECORD_BUF || t->len > sizeof(g_compact)) {
        cs_log_fail("compact (record too large)", RESONA_ERR_FULL);
        return false;
    }
    memcpy(g_compact + img, t->rec, t->len);
    t->p_off[target] = (uint16_t)img; /* relative until dest is chosen */
    t->p_len[target] = (uint16_t)t->len;
    t->p_crc[target] = crc32_bytes(g_compact + img, t->len - 4U);
    img += t->len;
    for (int i = 0; i < entries_total; ++i) {
        if (i == target || i >= g_entries || g_ent_state[i] != 1U) {
            continue;
        }
        if (P->app_store_read(g_ent_off[i], g_tx, g_ent_len[i]) != RESONA_OK) {
            cs_log_fail("compact (read)", RESONA_ERR_STORAGE);
            return false;
        }
        if (img + g_ent_len[i] > sizeof(g_compact)) {
            cs_log_fail("compact (image full)", RESONA_ERR_FULL);
            return false;
        }
        memcpy(g_compact + img, g_tx, g_ent_len[i]);
        t->p_off[i] = (uint16_t)img;
        t->p_len[i] = g_ent_len[i];
        t->p_crc[i] = crc32_bytes(g_compact + img, g_ent_len[i] - 4U);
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
        cs_log_fail("compact (store full)", RESONA_ERR_FULL);
        return false;
    }
    for (int i = 0; i < entries_total; ++i) {
        if (t->p_len[i] != 0U) {
            t->p_off[i] = (uint16_t)(dest + t->p_off[i]);
        }
        t->p_state[i] = t->p_len[i] != 0U ? 1U : 0U;
    }
    /* If the new image starts over the old payload area, save the old bytes
     * first so a failed payload/directory write can roll them back. */
    {
        uint32_t old_end = payload_end();
        uint32_t old_base = g_payload;

        if (dest < old_end && old_end > old_base) {
            uint32_t backup_len = old_end - old_base;

            if (backup_len > sizeof(g_restore_buf) ||
                P->app_store_read(old_base, g_restore_buf,
                                  backup_len) != RESONA_OK) {
                cs_log_fail("compact (backup read)", RESONA_ERR_STORAGE);
                return false;
            }
            g_restore_off = old_base;
            g_restore_len = backup_len;
            g_restore_pos = 0U;
            g_restore_valid = true;
        }
    }
    t->p_entries = entries_total;
    t->p_payload = payload_base;
    t->dest = dest;
    t->img_len = img;
    t->img_pos = 0U;
    t->phase = PH_PAYLOAD;
    return true;
}

/* Drop an extension record in CS_EXT_IDX whose feature magic is not compiled
 * into this build. Called when settings are saved so a firmware without the
 * feature reclaims the stale space instead of carrying it forever. Old
 * firmware has no such hook and simply ignores the opaque entry. */
static void txn_prune_unsupported_extensions(void)
{
    uint8_t hdr[8];
    uint32_t len;
    cs_txn_t *t;

    if (g_entries <= (int)CS_EXT_IDX || g_ent_state[CS_EXT_IDX] != 1U) {
        return;
    }
    len = g_ent_len[CS_EXT_IDX];
    if (len < 12U || len > CS_RECORD_BUF ||
        P->app_store_read(g_ent_off[CS_EXT_IDX], hdr, sizeof(hdr)) != RESONA_OK) {
        return;
    }
    if (get32(hdr, 0U) != CS_EXT_MAGIC || extension_supported(get32(hdr, 4U))) {
        return;
    }
    t = txn_enqueue_slot((int)CS_EXT_IDX);
    if (t) {
        memset(t->rec, 0, sizeof(t->rec));
        t->len = 0U;
    }
}

static bool txn_prep(cs_txn_t *t)
{
    int idx = t->idx;

    g_restore_valid = false;
    if (t->len == 0U) {
        /* Clear a directory entry (used to prune an unsupported extension):
         * no payload write, only the directory update commits the removal. */
        if (idx >= g_entries || idx < 0) {
            return false;
        }
        memcpy(t->p_off, g_ent_off, sizeof(t->p_off));
        memcpy(t->p_len, g_ent_len, sizeof(t->p_len));
        memcpy(t->p_crc, g_ent_crc, sizeof(t->p_crc));
        memcpy(t->p_state, g_ent_state, sizeof(t->p_state));
        t->p_off[idx] = 0U;
        t->p_len[idx] = 0U;
        t->p_crc[idx] = 0U;
        t->p_state[idx] = 0U;
        t->p_entries = g_entries;
        t->p_payload = g_payload;
        t->dest = 0U;
        t->img_len = 0U;
        t->phase = PH_DIR;
        return true;
    }
    if (idx >= g_entries) {
        /* First save at a new directory entry (the catalog on a 12-entry
         * store, the solo snapshot afterwards): expand the directory to
         * the maximum by compacting payloads to the new base. */
        return txn_prep_compact(t, (int)CS_DIR_ENTRIES_MAX,
                                payload_start_for((int)CS_DIR_ENTRIES_MAX));
    }
    /* Pending directory starts as a copy of the live one; only the
     * target entry changes, and RAM is committed at PH_DIR. */
    memcpy(t->p_off, g_ent_off, sizeof(t->p_off));
    memcpy(t->p_len, g_ent_len, sizeof(t->p_len));
    memcpy(t->p_crc, g_ent_crc, sizeof(t->p_crc));
    memcpy(t->p_state, g_ent_state, sizeof(t->p_state));
    t->p_entries = g_entries;
    t->p_payload = g_payload;
    /* Prefer appending the new record over overwriting the old one in
     * place: until the directory write commits, the old directory still
     * points at the old record and must stay loadable. In-place overwrite
     * is only a last resort when there is no trailing room to append. */
    if (payload_end() + t->len <= g_store_size) {
        uint32_t off = payload_end();

        t->p_off[idx] = (uint16_t)off;
        t->p_len[idx] = (uint16_t)t->len;
        t->p_crc[idx] = crc32_bytes(t->rec, t->len - 4U);
        t->p_state[idx] = 1U;
        t->dest = off;
        t->img_len = 0U;
        t->phase = PH_PAYLOAD;
        return true;
    }
    if (g_ent_state[idx] == 1U && t->len <= g_ent_len[idx] &&
        P->app_store_read(g_ent_off[idx], g_restore_buf,
                          g_ent_len[idx]) == RESONA_OK) {
        g_restore_len = g_ent_len[idx];
        g_restore_off = g_ent_off[idx];
        g_restore_pos = 0U;
        g_restore_valid = true;
        t->p_len[idx] = (uint16_t)t->len;
        t->p_crc[idx] = crc32_bytes(t->rec, t->len - 4U);
        t->dest = g_ent_off[idx];
        t->img_len = 0U;
        t->phase = PH_PAYLOAD;
        return true;
    }
    return txn_prep_compact(t, g_entries, g_payload);
}

/* Perform ONE store-write step for the oldest queued transaction.
 * Called from chain.c's periodic timer event: each call is its own
 * event, so a single ~100 ms flash write stays well inside the 200 ms
 * event budget. No-op when the queue is empty. */
void cs_pump(void)
{
    cs_txn_t *t;
    int rc;

    if (!P || g_txn_count == 0) {
        return;
    }
    t = &g_txns[0];
    if (t->kind == TXN_SETTINGS) {
        rc = P->app_store_write(0U, t->settings, CS_SETTINGS_BYTES);
        if (rc != RESONA_OK) {
            cs_log_fail("settings write", rc);
        }
        txn_pop();
        return;
    }
    switch (t->phase) {
    case PH_PREP:
        if (!txn_prep(t)) { /* failure already logged */
            txn_end_slot(t, CS_SLOT_SAVE_FAILED);
        }
        break;
    case PH_PAYLOAD:
        if (t->img_len != 0U) {
            uint32_t left = t->img_len - t->img_pos;
            uint32_t n = left > CS_WRITE_CHUNK ? CS_WRITE_CHUNK : left;

            rc = P->app_store_write(t->dest + t->img_pos,
                                    g_compact + t->img_pos, n);
            if (rc != RESONA_OK) {
                cs_log_fail("payload write", rc);
                if (g_restore_valid) {
                    t->phase = PH_RESTORE;
                } else {
                    txn_end_slot(t, CS_SLOT_SAVE_FAILED);
                }
                break;
            }
            t->img_pos += n;
            if (t->img_pos >= t->img_len) {
                t->phase = PH_DIR;
            }
        } else {
            rc = P->app_store_write(t->dest, t->rec, t->len);
            if (rc != RESONA_OK) {
                cs_log_fail("payload write", rc);
                if (g_restore_valid) {
                    t->phase = PH_RESTORE;
                } else {
                    txn_end_slot(t, CS_SLOT_SAVE_FAILED);
                }
                break;
            }
            t->phase = PH_DIR;
        }
        break;
    case PH_DIR: {
        uint32_t dir_bytes = build_directory_image(t->p_off, t->p_len,
                                                   t->p_crc, t->p_state,
                                                   t->p_entries);

        rc = P->app_store_write(CS_DIR_OFFSET, g_dirimage, dir_bytes);
        if (rc != RESONA_OK) {
            cs_log_fail("directory write", rc);
            if (g_restore_valid) {
                t->phase = PH_RESTORE;
            } else {
                txn_end_slot(t, CS_SLOT_SAVE_FAILED);
            }
            break;
        }
        /* Commit point: RAM now matches the on-flash directory. */
        memcpy(g_ent_off, t->p_off, sizeof(g_ent_off));
        memcpy(g_ent_len, t->p_len, sizeof(g_ent_len));
        memcpy(g_ent_crc, t->p_crc, sizeof(g_ent_crc));
        memcpy(g_ent_state, t->p_state, sizeof(g_ent_state));
        g_entries = t->p_entries;
        g_payload = t->p_payload;
        if (g_slots > g_entries) {
            g_slots = g_entries;
        }
        txn_end_slot(t, CS_SLOT_SAVE_OK);
        break;
    }
    case PH_RESTORE: {
        uint32_t left = g_restore_len - g_restore_pos;
        uint32_t n = left > CS_WRITE_CHUNK ? CS_WRITE_CHUNK : left;

        rc = P->app_store_write(g_restore_off + g_restore_pos,
                                g_restore_buf + g_restore_pos, n);
        if (rc != RESONA_OK) {
            cs_log_fail("rollback write", rc);
            txn_end_slot(t, CS_SLOT_SAVE_FAILED);
            break;
        }
        g_restore_pos += n;
        if (g_restore_pos < g_restore_len) {
            break; /* keep restoring one chunk per tick */
        }
        txn_end_slot(t, CS_SLOT_SAVE_FAILED);
        break;
    }
    default:
        txn_end_slot(t, CS_SLOT_SAVE_FAILED);
        break;
    }
}

/* ---- preset slot records ------------------------------------------------------- */

/* ---- preset settings TLV payload (PST1 v2) --------------------------------
 * Repeated entries {u8 key_id, u8 value_len, u8 value[value_len]}, all bytes
 * 7-bit safe (<0x80), unique key ids, total payload <=192 bytes. Empty payload
 * means no settings / no section. */
bool cs_preset_settings_valid(const uint8_t *data, uint32_t len)
{
    uint8_t seen[16];
    uint32_t pos = 0U;

    if (len == 0U) {
        return true;
    }
    if (!data || len > CS_PRESET_SETTINGS_MAX) {
        return false;
    }
    memset(seen, 0, sizeof(seen));
    while (pos < len) {
        uint32_t id;
        uint32_t vl;

        if (pos + 2U > len) {
            return false;
        }
        id = data[pos++];
        vl = data[pos++];
        if (id == 0U || id >= 128U || vl == 0U || vl >= 128U ||
            pos + vl > len) {
            return false;
        }
        if ((seen[id >> 3] & (uint8_t)(1U << (id & 7U))) != 0U) {
            return false;
        }
        seen[id >> 3] |= (uint8_t)(1U << (id & 7U));
        if (id == CS_PRESET_SETTING_SCENE_FADE_SPEED && vl != 2U) {
            return false;
        }
        if ((id == CS_PRESET_SETTING_PARALLEL ||
             id == CS_PRESET_SETTING_PARALLEL_MIX) && vl != 1U) {
            return false;
        }
        for (uint32_t i = 0U; i < vl; ++i) {
            if (data[pos + i] >= 0x80U) {
                return false;
            }
        }
        pos += vl;
    }
    return pos == len;
}

/* Preset record v3 ('RCS2', PRESET-FORMAT.md): fixed envelope header,
 * then length-prefixed typed sections, then a whole-record CRC32. The
 * parser collects sections by type in any order (FX and optional SCENES
 * today); unknown section types are skipped by length so additive fields
 * (e.g. a future PRESET_SETTINGS section) do not disturb the envelope. */
#define CS_SECTION_HDR_BYTES 8U

static bool section_open(uint8_t *buf, uint32_t cap, uint32_t *pos,
                         uint32_t type, uint8_t version, uint32_t *hdr_pos)
{
    if (*pos + CS_SECTION_HDR_BYTES > cap) {
        return false;
    }
    *hdr_pos = *pos;
    put32(buf, *pos, type);
    put16(buf, *pos + 4U, 0U); /* payload length placeholder */
    buf[*pos + 6U] = version;
    buf[*pos + 7U] = 0U; /* flags: reserved, must be 0 */
    *pos += CS_SECTION_HDR_BYTES;
    return true;
}

static bool section_close(uint8_t *buf, uint32_t *pos, uint32_t hdr_pos)
{
    uint32_t plen = *pos - (hdr_pos + CS_SECTION_HDR_BYTES);

    if (plen > 0xFFFFU) {
        return false;
    }
    put16(buf, hdr_pos + 4U, (uint16_t)plen);
    return true;
}

/* FX section payload v1: u8 count, u8 reserved, then count effect blocks
 * (the compact block layout used before: u16 rec_len, fields, pack identity
 * + crc for packs only, u16 q[param_count]). */
static bool serialize_fx_section(const cs_slot_t *in, uint8_t *buf, uint32_t cap,
                                 uint32_t *pos, uint32_t count)
{
    uint32_t hdr;

    if (!section_open(buf, cap, pos, CS_SEC_FX_MAGIC, 1U, &hdr)) {
        return false;
    }
    if (*pos + 2U > cap) {
        return false;
    }
    buf[(*pos)++] = (uint8_t)count;
    buf[(*pos)++] = 0U;
    for (uint32_t e = 0U; e < count; ++e) {
        const cs_fx_record_t *r = &in->fx[e];
        uint32_t start = *pos;
        uint32_t pc = r->param_count > CG_MAX_PARAMS ? CG_MAX_PARAMS :
                      r->param_count;

        if (*pos + 8U > cap) {
            return false;
        }
        *pos += 2U; /* rec_len placeholder */
        buf[(*pos)++] = r->kind;
        buf[(*pos)++] = r->engine;
        buf[(*pos)++] = r->variant;
        buf[(*pos)++] = r->enabled;
        buf[(*pos)++] = r->model;
        buf[(*pos)++] = (uint8_t)pc; /* header byte matches the params written */
        /* Always emit the pack section for packs (id_len may be 0): the
         * parser expects it whenever a pack block has bytes remaining,
         * and an empty id must not let it swallow the param bytes. */
        if (r->kind == FX_KIND_PACK) {
            uint32_t id_len = 0U;

            while (id_len < CG_PACK_ID_BYTES && r->pack_id[id_len] != '\0') {
                ++id_len;
            }
            if (*pos + 1U + id_len + 4U > cap) {
                return false;
            }
            buf[(*pos)++] = (uint8_t)id_len;
            memcpy(buf + *pos, r->pack_id, id_len);
            *pos += id_len;
            put32(buf, *pos, r->pack_crc32);
            *pos += 4U;
        }
        if (*pos + pc * 2U > cap) {
            return false;
        }
        for (uint32_t p = 0U; p < pc; ++p) {
            put16(buf, *pos, r->q[p]);
            *pos += 2U;
        }
        put16(buf, start, (uint16_t)(*pos - start));
    }
    return section_close(buf, pos, hdr);
}

/* Scenes section payload v1 (SCENES-SPEC.md §4): u8 present_mask,
 * u8 union_fx_count, u8 reserved, union table, then dense per-scene blocks.
 * Omitted entirely when no optional scene is present. */
static bool serialize_scenes_section(const cs_slot_t *in, uint8_t *buf,
                                     uint32_t cap, uint32_t *pos,
                                     uint32_t count)
{
    uint32_t mask = 0U;
    uint32_t hdr;
    uint8_t ufx[CG_MAX_FX];
    uint8_t uflags[CG_MAX_FX];
    uint8_t un[CG_MAX_FX];
    uint8_t uidx[CG_MAX_FX][CG_MAX_PARAMS];
    uint32_t ucnt = 0U;

    for (uint32_t s = 0U; s < CS_SCENE_COUNT; ++s) {
        if (in->scene_present[s]) {
            mask |= 1U << s;
        }
    }
    if (mask == 0U) {
        return true;
    }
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
                if (in->scene_present[s] && in->scene_q[s][e][p] != r->q[p]) {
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
    if (!section_open(buf, cap, pos, CS_SEC_SCENES_MAGIC, 1U, &hdr)) {
        return false;
    }
    if (*pos + 3U > cap) {
        return false;
    }
    buf[(*pos)++] = (uint8_t)mask;
    buf[(*pos)++] = (uint8_t)ucnt;
    buf[(*pos)++] = 0U;
    for (uint32_t u = 0U; u < ucnt; ++u) {
        if (*pos + 3U + un[u] > cap) {
            return false;
        }
        buf[(*pos)++] = ufx[u];
        buf[(*pos)++] = uflags[u];
        buf[(*pos)++] = un[u];
        memcpy(buf + *pos, uidx[u], un[u]);
        *pos += un[u];
    }
    for (uint32_t s = 0U; s < CS_SCENE_COUNT; ++s) {
        uint32_t slen = 3U;

        if (!in->scene_present[s]) {
            continue;
        }
        for (uint32_t u = 0U; u < ucnt; ++u) {
            slen += (uflags[u] & 1U) + 2U * un[u];
        }
        if (*pos + slen > cap) {
            return false;
        }
        put16(buf, *pos, (uint16_t)slen);
        buf[*pos + 2U] = (uint8_t)(s + 2U);
        *pos += 3U;
        for (uint32_t u = 0U; u < ucnt; ++u) {
            uint32_t e = ufx[u];

            if (uflags[u] & 1U) {
                buf[(*pos)++] = in->scene_enabled[s][e] ? 1U : 0U;
            }
            for (uint32_t j = 0U; j < un[u]; ++j) {
                put16(buf, *pos, in->scene_q[s][e][uidx[u][j]]);
                *pos += 2U;
            }
        }
    }
    return section_close(buf, pos, hdr);
}

/* Preset settings section payload v2: raw TLV entries (see validator). Omitted
 * entirely when no settings are present. */
static bool serialize_settings_section(const cs_slot_t *in, uint8_t *buf,
                                       uint32_t cap, uint32_t *pos)
{
    uint32_t len = in->settings_len;
    uint32_t hdr;

    if (len == 0U) {
        return true;
    }
    if (len > CS_PRESET_SETTINGS_MAX ||
        !cs_preset_settings_valid(in->settings, len)) {
        return false;
    }
    if (!section_open(buf, cap, pos, CS_SEC_SETTINGS_MAGIC, 2U, &hdr)) {
        return false;
    }
    if (*pos + len > cap) {
        return false;
    }
    memcpy(buf + *pos, in->settings, len);
    *pos += len;
    return section_close(buf, pos, hdr);
}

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
    buf[4] = CS_RECORD_VERSION;
    buf[5] = in->bypass;
    buf[6] = (uint8_t)name_len;
    buf[7] = 0U; /* flags: reserved, must be 0 */
    memcpy(buf + 10U, in->name, name_len);
    pos = 10U + name_len;
    if (!serialize_fx_section(in, buf, cap, &pos, count) ||
        !serialize_scenes_section(in, buf, cap, &pos, count) ||
        !serialize_settings_section(in, buf, cap, &pos)) {
        return false;
    }
    if (pos + 4U > cap) {
        return false;
    }
    put16(buf, 8U, (uint16_t)(pos + 4U)); /* total record length incl CRC */
    put32(buf, pos, crc32_bytes(buf, pos));
    *out_len = pos + 4U;
    return true;
}

/* FX section payload v1. Fills out->fx/out->count; false on any malformed
 * field, partial effect block or unexpected trailing payload bytes. */
static bool parse_fx_section(const uint8_t *buf, uint32_t len, cs_slot_t *out)
{
    uint32_t count;
    uint32_t pos;

    if (len < 2U || buf[1] != 0U) {
        return false;
    }
    count = buf[0];
    if (count > CG_MAX_FX) {
        return false;
    }
    out->count = (uint8_t)count;
    pos = 2U;
    for (uint32_t e = 0U; e < count; ++e) {
        cs_fx_record_t *r = &out->fx[e];
        uint32_t rec_len;
        uint32_t rest;
        uint32_t o;

        if (pos + 8U > len) {
            return false;
        }
        rec_len = get16(buf, pos);
        rest = pos + rec_len;
        if (rec_len < 8U || rest > len) {
            return false;
        }
        r->kind = buf[pos + 2U];
        r->engine = buf[pos + 3U];
        r->variant = buf[pos + 4U];
        r->enabled = buf[pos + 5U];
        r->model = buf[pos + 6U];
        r->param_count = buf[pos + 7U];
        if (r->enabled > 1U || r->param_count > CG_MAX_PARAMS) {
            return false;
        }
        o = pos + 8U;
        if (r->kind == FX_KIND_PACK) {
            uint32_t id_len;

            if (r->engine != 0U || o >= rest) {
                return false;
            }
            id_len = buf[o++];
            if (id_len > CG_PACK_ID_BYTES || o + id_len + 4U > rest) {
                return false;
            }
            memcpy(r->pack_id, buf + o, id_len);
            r->pack_id[id_len] = '\0';
            o += id_len;
            r->pack_crc32 = get32(buf, o);
            o += 4U;
        } else if (r->kind == FX_KIND_FACTORY) {
            if (r->engine < RESONA_ENGINE_GATE || r->engine > RESONA_ENGINE_CAB) {
                return false;
            }
        } else {
            return false;
        }
        if (o + (uint32_t)r->param_count * 2U > rest) {
            return false;
        }
        for (uint32_t p = 0U; p < r->param_count; ++p) {
            r->q[p] = get16(buf, o + p * 2U);
        }
        /* Bytes after the declared parameters inside rec_len are reserved
         * for future additive effect fields; ignore them. */
        pos = rest;
    }
    return pos == len;
}

/* Scenes section payload v1 (SCENES-SPEC.md §4). Validated fully before
 * anything is committed; false leaves the base preset intact with no
 * optional scenes. */
static bool parse_scenes_section(const uint8_t *buf, uint32_t len,
                                 cs_slot_t *out)
{
    uint32_t mask;
    uint32_t ucnt;
    uint32_t dense_len = 3U;
    uint8_t ufx[CG_MAX_FX];
    uint8_t uflags[CG_MAX_FX];
    uint8_t un[CG_MAX_FX];
    uint8_t uidx[CG_MAX_FX][CG_MAX_PARAMS];
    uint32_t u;
    uint32_t w;
    uint32_t prev_fx = 0U;
    bool ok;

    if (len < 3U) {
        return false;
    }
    mask = buf[0];
    ucnt = buf[1];
    ok = buf[2] == 0U && mask != 0U && (mask & 0xF0U) == 0U &&
         ucnt <= CG_MAX_FX;
    u = 3U;
    for (uint32_t ui = 0U; ok && ui < ucnt; ++ui) {
        uint32_t fx;
        uint32_t flags;
        uint32_t n;
        uint32_t prev_p = 0U;

        if (u + 3U > len) {
            ok = false;
            break;
        }
        fx = buf[u];
        flags = buf[u + 1U];
        n = buf[u + 2U];
        if (fx >= out->count || (ui != 0U && fx <= prev_fx) ||
            (flags & ~1U) != 0U || n > CG_MAX_PARAMS ||
            u + 3U + n > len) {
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
    w = u;
    for (uint32_t s = 0U; ok && s < CS_SCENE_COUNT; ++s) {
        uint32_t cur;

        if ((mask & (1U << s)) == 0U) {
            continue;
        }
        if (w + dense_len > len || get16(buf, w) != dense_len ||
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
    if (ok && w != len) {
        ok = false;
    }
    if (!ok) {
        return false;
    }
    for (uint32_t s = 0U; s < CS_SCENE_COUNT; ++s) {
        if ((mask & (1U << s)) == 0U) {
            continue;
        }
        out->scene_present[s] = 1U;
        for (uint32_t e = 0U; e < out->count; ++e) {
            out->scene_enabled[s][e] = out->fx[e].enabled ? 1U : 0U;
            for (uint32_t p = 0U; p < out->fx[e].param_count; ++p) {
                out->scene_q[s][e][p] = out->fx[e].q[p];
            }
        }
    }
    w = u;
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
            for (uint32_t j = 0U; j < un[ui]; ++j) {
                out->scene_q[s][e][uidx[ui][j]] = get16(buf, w);
                w += 2U;
            }
        }
    }
    return true;
}

static bool parse_slot(const uint8_t *buf, uint32_t len, cs_slot_t *out)
{
    static const uint8_t NO_SECTION[1] = { 0U };
    const uint8_t *fx_payload = NO_SECTION;
    const uint8_t *scene_payload = NO_SECTION;
    const uint8_t *settings_payload = NO_SECTION;
    uint32_t fx_len = 0U;
    uint32_t scene_len = 0U;
    uint32_t settings_len = 0U;
    bool has_fx = false;
    bool has_scenes = false;
    bool has_settings = false;
    bool drop_settings = false;
    uint32_t name_len;
    uint32_t pos;
    uint32_t end;

    if (len < 14U || get32(buf, 0U) != CS_SLOT_MAGIC ||
        buf[4] != CS_RECORD_VERSION || buf[5] > 1U || buf[7] != 0U ||
        get16(buf, 8U) != len || get32(buf, len - 4U) != crc32_bytes(buf, len - 4U)) {
        return false;
    }
    name_len = buf[6];
    if (name_len > 15U || 10U + name_len > len - 4U) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->magic = CS_SLOT_MAGIC;
    out->version = CS_RECORD_VERSION;
    out->bypass = buf[5];
    out->crc32 = get32(buf, len - 4U);
    memcpy(out->name, buf + 10U, name_len);
    out->name[name_len] = '\0';
    pos = 10U + name_len;
    end = len - 4U;
    while (pos < end) {
        uint32_t type;
        uint32_t plen;
        uint32_t pstart;
        uint8_t version;

        if (pos + CS_SECTION_HDR_BYTES > end) {
            return false;
        }
        type = get32(buf, pos);
        plen = get16(buf, pos + 4U);
        version = buf[pos + 6U];
        pstart = pos + CS_SECTION_HDR_BYTES;
        if (pstart + plen > end) {
            return false;
        }
        if (type == CS_SEC_FX_MAGIC && version == 1U) {
            if (buf[pos + 7U] != 0U || has_fx) {
                return false;
            }
            fx_payload = buf + pstart;
            fx_len = plen;
            has_fx = true;
        } else if (type == CS_SEC_SCENES_MAGIC && version == 1U) {
            if (buf[pos + 7U] != 0U || has_scenes) {
                return false;
            }
            scene_payload = buf + pstart;
            scene_len = plen;
            has_scenes = true;
        } else if (type == CS_SEC_SETTINGS_MAGIC && version == 2U) {
            /* PST1 is optional: a malformed section (nonzero reserved
             * flags, duplicate section or bad payload) is ignored rather
             * than rejecting a preset whose chain/scenes are valid. */
            if (drop_settings || buf[pos + 7U] != 0U || has_settings) {
                drop_settings = true;
                has_settings = false;
                settings_payload = NO_SECTION;
                settings_len = 0U;
            } else {
                settings_payload = buf + pstart;
                settings_len = plen;
                has_settings = true;
            }
        }
        /* Unknown section types/versions are skipped by length; the record
         * still loads if the required sections are present. */
        pos = pstart + plen;
    }
    if (pos != end || !has_fx || !parse_fx_section(fx_payload, fx_len, out)) {
        return false;
    }
    if (has_scenes && !parse_scenes_section(scene_payload, scene_len, out)) {
        /* Invalid scene section: ignore scenes completely, keep base. */
        memset(out->scene_present, 0, sizeof(out->scene_present));
        memset(out->scene_enabled, 0, sizeof(out->scene_enabled));
        memset(out->scene_q, 0, sizeof(out->scene_q));
    }
    if (!drop_settings && has_settings &&
        settings_len <= CS_PRESET_SETTINGS_MAX &&
        cs_preset_settings_valid(settings_payload, settings_len)) {
        memcpy(out->settings, settings_payload, settings_len);
        out->settings_len = (uint8_t)settings_len;
    }
    /* Malformed or old-format PST1 is ignored: preset loads without settings. */
    return true;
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
    {
        cs_txn_t *t = txn_enqueue_slot(slot);

        if (!t) {
            return RESONA_ERR_BUSY;
        }
        memcpy(t->rec, g_tx, len);
        t->len = len;
    }
    return RESONA_OK;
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
    {
        cs_txn_t *t = txn_enqueue_slot((int)CS_SNAPSHOT_IDX);

        if (!t) {
            return RESONA_ERR_BUSY;
        }
        memcpy(t->rec, g_tx, len);
        t->len = len;
    }
    return RESONA_OK;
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
    {
        cs_txn_t *t = txn_enqueue_slot((int)CS_CATALOG_IDX);

        if (!t) {
            return RESONA_ERR_BUSY;
        }
        memcpy(t->rec, g_tx, pos + 4U);
        t->len = pos + 4U;
    }
    return RESONA_OK;
}
/* ---- custom MIDI controls (generic extension record) --------------------------- */

static bool printable_str(const char *s, uint32_t len)
{
    if (len == 0U) {
        return false;
    }
    for (uint32_t i = 0U; i < len; ++i) {
        uint8_t c = (uint8_t)s[i];

        if (c < 0x20U || c >= 0x7FU) {
            return false;
        }
    }
    return true;
}

static bool midi_entry_valid(const cs_midi_map_entry_t *e)
{
    uint32_t ll = strn_len(e->effect_label, sizeof(e->effect_label));
    uint32_t pl = strn_len(e->param_name, sizeof(e->param_name));

    if (e->cc >= 128U || e->mode > 1U || e->preset > CS_MAX_SLOTS ||
        (e->param_index != CS_MIDI_MAP_PARAM_TOGGLE &&
         e->param_index >= CG_MAX_PARAMS) || ll == 0U ||
        ll >= sizeof(e->effect_label) || pl == 0U ||
        pl >= sizeof(e->param_name) || !printable_str(e->effect_label, ll) ||
        !printable_str(e->param_name, pl)) {
        return false;
    }
    if (e->kind == FX_KIND_FACTORY) {
        return e->engine >= 1U && e->engine <= 5U &&
               (e->mode == 0U || e->param_index == CS_MIDI_MAP_PARAM_TOGGLE);
    }
    if (e->kind == FX_KIND_PACK) {
        return e->engine == 0U;
    }
    return false;
}

int cs_load_midi_map(cs_midi_map_entry_t *out, int max_out)
{
    uint32_t len;
    uint32_t pos;
    uint32_t end;
    uint32_t count;
    int n = 0;

    if (!out || max_out <= 0 || g_entries <= (int)CS_EXT_IDX ||
        g_ent_state[CS_EXT_IDX] != 1U) {
        return 0;
    }
    len = g_ent_len[CS_EXT_IDX];
    if (len < 16U || len > CS_RECORD_BUF ||
        P->app_store_read(g_ent_off[CS_EXT_IDX], g_tx, len) != RESONA_OK ||
        get32(g_tx, 0U) != CS_EXT_MAGIC ||
        get32(g_tx, 4U) != CS_MIDI_MAP_MAGIC || g_tx[8] != 1U ||
        get32(g_tx, len - 4U) != crc32_bytes(g_tx, len - 4U) ||
        get32(g_tx, len - 4U) != g_ent_crc[CS_EXT_IDX]) {
        return 0;
    }
    memset(out, 0, (size_t)max_out * sizeof(out[0]));
    count = g_tx[9];
    pos = 12U;
    end = len - 4U;
    if (count > (uint32_t)max_out || count > CS_MIDI_MAP_MAX) {
        return 0;
    }
    while (n < (int)count && pos < end) {
        cs_midi_map_entry_t *e = &out[n];
        uint32_t ll;
        uint32_t pl;

        if (pos + 10U > end) {
            return 0;
        }
        e->cc = g_tx[pos++];
        e->mode = g_tx[pos++];
        e->preset = g_tx[pos++];
        e->param_index = g_tx[pos++];
        e->kind = g_tx[pos++];
        e->engine = g_tx[pos++];
        e->effect_hash = get32(g_tx, pos);
        pos += 4U;
        ll = g_tx[pos++];
        if (ll == 0U || ll >= sizeof(e->effect_label) || pos + ll > end) {
            return 0;
        }
        memcpy(e->effect_label, g_tx + pos, ll);
        e->effect_label[ll] = '\0';
        pos += ll;
        if (pos >= end) {
            return 0;
        }
        pl = g_tx[pos++];
        if (pl == 0U || pl >= sizeof(e->param_name) || pos + pl > end) {
            return 0;
        }
        memcpy(e->param_name, g_tx + pos, pl);
        e->param_name[pl] = '\0';
        pos += pl;
        if (!midi_entry_valid(e)) {
            return 0;
        }
        ++n;
    }
    if (pos != end || n != (int)count) {
        return 0;
    }
    return n;
}

int cs_save_midi_map(const cs_midi_map_entry_t *entries, int count)
{
    uint32_t pos;

    if (count < 0 || count > (int)CS_MIDI_MAP_MAX ||
        (count > 0 && !entries)) {
        return RESONA_ERR_ARG;
    }
    if (!g_slots) {
        return RESONA_ERR_FULL;
    }
    for (int i = 0; i < count; ++i) {
        if (!midi_entry_valid(&entries[i])) {
            return RESONA_ERR_ARG;
        }
    }
    if (count == 0) {
        /* Removing the last control clears the extension directory entry
         * completely instead of leaving an empty header blob behind. */
        if (g_entries <= (int)CS_EXT_IDX || g_ent_state[CS_EXT_IDX] != 1U) {
            return RESONA_OK;
        }
        cs_txn_t *ct = txn_enqueue_slot((int)CS_EXT_IDX);

        if (!ct) {
            return RESONA_ERR_BUSY;
        }
        memset(ct->rec, 0, sizeof(ct->rec));
        ct->len = 0U;
        return RESONA_OK;
    }
    memset(g_tx, 0, 12U);
    put32(g_tx, 0U, CS_EXT_MAGIC);
    put32(g_tx, 4U, CS_MIDI_MAP_MAGIC);
    g_tx[8] = 1U;
    g_tx[9] = (uint8_t)count;
    pos = 12U;
    for (int i = 0; i < count; ++i) {
        const cs_midi_map_entry_t *e = &entries[i];
        uint32_t ll = strn_len(e->effect_label, sizeof(e->effect_label));
        uint32_t pl = strn_len(e->param_name, sizeof(e->param_name));

        if (pos + 10U + 1U + ll + 1U + pl + 4U > sizeof(g_tx)) {
            return RESONA_ERR_FULL;
        }
        g_tx[pos++] = e->cc;
        g_tx[pos++] = e->mode;
        g_tx[pos++] = e->preset;
        g_tx[pos++] = e->param_index;
        g_tx[pos++] = e->kind;
        g_tx[pos++] = e->engine;
        put32(g_tx, pos, e->effect_hash);
        pos += 4U;
        g_tx[pos++] = (uint8_t)ll;
        memcpy(g_tx + pos, e->effect_label, ll);
        pos += ll;
        g_tx[pos++] = (uint8_t)pl;
        memcpy(g_tx + pos, e->param_name, pl);
        pos += pl;
    }
    put32(g_tx, pos, crc32_bytes(g_tx, pos));
    {
        cs_txn_t *t = txn_enqueue_slot((int)CS_EXT_IDX);

        if (!t) {
            return RESONA_ERR_BUSY;
        }
        memcpy(t->rec, g_tx, pos + 4U);
        t->len = pos + 4U;
    }
    return RESONA_OK;
}

