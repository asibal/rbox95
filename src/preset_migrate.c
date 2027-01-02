/* TEMPORARY: migrate old-format ('RCS1', format v2) preset slot records to
 * the current 'RCS2' record format. See preset_migrate.h for the removal
 * checklist. The old parser and store-directory reader are duplicated here
 * on purpose: keeping them out of chain_store.c means deleting this module
 * and its small chain.c hooks leaves the core store untouched. */
#include "preset_migrate.h"

#include <resona/libc.h>

#include "chain_store.h"

#define PM_DIR_OFFSET      128U
#define PM_DIR_HDR         16U
#define PM_DIR_ENTRY       16U
#define PM_DIR_ENTRIES_MAX (CS_MAX_SLOTS + 2U)
#define PM_RECORD_CAP      2048U /* old chain_store CS_RECORD_BUF */

#define PM_OLD_SLOT_MAGIC  0x31534352U /* 'RCS1' */
#define PM_OLD_SLOT_VERSION 2U
#define PM_OLD_SCENE_MAGIC 0x31435352U /* 'RSC1' */

enum { PM_CLASS_NONE = 0, PM_CLASS_OLD, PM_CLASS_NEW };
enum { PM_IDLE = 0, PM_NEED_NEXT, PM_WAIT_IDLE };

static const resona_platform *P;
static bool g_avail;
static bool g_avail_valid;
static uint16_t g_pending_mask;
static uint8_t g_state;
static uint8_t *g_rec_buf;
static cs_slot_t *g_slot_buf;
static int g_wait_slot = -1;

/* ---- little-endian / CRC helpers (duplicated from chain_store.c) ---------- */

static uint16_t pm_get16(const uint8_t *b, uint32_t off)
{
    return (uint16_t)(b[off] | ((uint16_t)b[off + 1U] << 8));
}

static uint32_t pm_get32(const uint8_t *b, uint32_t off)
{
    return (uint32_t)pm_get16(b, off) | ((uint32_t)pm_get16(b, off + 2U) << 16);
}

static uint32_t pm_crc_update(uint32_t crc, const uint8_t *p, uint32_t n)
{
    for (uint32_t i = 0U; i < n; ++i) {
        crc ^= p[i];
        for (unsigned bit = 0U; bit < 8U; ++bit) {
            crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
        }
    }
    return crc;
}

static uint32_t pm_crc32(const void *data, uint32_t bytes)
{
    return ~pm_crc_update(0xFFFFFFFFU, (const uint8_t *)data, bytes);
}

/* ---- raw store directory reader -------------------------------------------- */

/* Read the RCD1 v2 directory header + entries into dir (max 240 bytes) and
 * return the adopted entry count. Mirrors the core init candidate scan so a
 * 12/13/14-entry old store is found. */
static bool pm_adopt_dir(uint8_t *dir, int *out_entries)
{
    uint8_t hdr[PM_DIR_HDR];
    int candidates[4];
    int ncand = 0;

    if (!P || !dir || !out_entries ||
        P->app_store_read(PM_DIR_OFFSET, hdr, sizeof(hdr)) != RESONA_OK) {
        return false;
    }
    if (pm_get32(hdr, 0U) != CS_DIR_MAGIC || hdr[4] != CS_DIR_VERSION) {
        return false;
    }
    {
        int stored = hdr[5];

        if (stored >= (int)CS_MAX_SLOTS && stored <= (int)PM_DIR_ENTRIES_MAX) {
            candidates[ncand++] = stored;
        }
    }
    for (int c = (int)PM_DIR_ENTRIES_MAX; c >= (int)CS_MAX_SLOTS; --c) {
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
        uint32_t bytes = PM_DIR_HDR + (uint32_t)c * PM_DIR_ENTRY;

        if (P->app_store_read(PM_DIR_OFFSET, dir, bytes) != RESONA_OK ||
            pm_get32(dir, 0U) != CS_DIR_MAGIC || dir[4] != CS_DIR_VERSION ||
            pm_get32(dir, 12U) != pm_crc32(dir + PM_DIR_HDR,
                                           (uint32_t)c * PM_DIR_ENTRY)) {
            continue;
        }
        *out_entries = c;
        return true;
    }
    return false;
}

static bool pm_find_entry(const uint8_t *dir, int entries, int slot,
                          uint16_t *off, uint16_t *len, uint32_t *crc)
{
    uint32_t o;
    uint32_t store_size = P->app_store_size();
    uint32_t payload_start = PM_DIR_OFFSET + PM_DIR_HDR +
                             (uint32_t)entries * PM_DIR_ENTRY;

    if (slot < 0 || slot >= (int)CS_MAX_SLOTS || slot >= entries) {
        return false;
    }
    o = PM_DIR_HDR + (uint32_t)slot * PM_DIR_ENTRY;
    if (dir[o + 8U] != 1U) {
        return false;
    }
    *off = pm_get16(dir, o);
    *len = pm_get16(dir, o + 2U);
    *crc = pm_get32(dir, o + 4U);
    if (*len < 12U || *len > PM_RECORD_CAP || *off < payload_start ||
        (uint32_t)*off + *len > store_size) {
        return false;
    }
    return true;
}

/* Classify one slot record by its magic/version + whole-record CRC without
 * needing a full-record RAM buffer. */
static int pm_classify(uint32_t off, uint32_t len, uint32_t entry_crc)
{
    uint8_t hdr[12];
    uint8_t chunk[128];
    uint8_t tail[4];
    uint32_t crc = 0xFFFFFFFFU;
    uint32_t remaining;
    uint32_t pos = 0U;
    uint32_t computed;

    if (!P || len < 14U || len > PM_RECORD_CAP ||
        off + len > P->app_store_size() ||
        P->app_store_read(off, hdr, sizeof(hdr)) != RESONA_OK) {
        return PM_CLASS_NONE;
    }
    remaining = len - 4U;
    while (remaining > 0U) {
        uint32_t n = remaining > sizeof(chunk) ? (uint32_t)sizeof(chunk) :
                                                 remaining;

        if (P->app_store_read(off + pos, chunk, n) != RESONA_OK) {
            return PM_CLASS_NONE;
        }
        crc = pm_crc_update(crc, chunk, n);
        pos += n;
        remaining -= n;
    }
    if (P->app_store_read(off + len - 4U, tail, sizeof(tail)) != RESONA_OK) {
        return PM_CLASS_NONE;
    }
    computed = ~crc;
    if (pm_get32(tail, 0U) != computed || computed != entry_crc ||
        pm_get16(hdr, 8U) != len) {
        return PM_CLASS_NONE;
    }
    if (pm_get32(hdr, 0U) == PM_OLD_SLOT_MAGIC &&
        hdr[4] == PM_OLD_SLOT_VERSION) {
        return PM_CLASS_OLD;
    }
    if (pm_get32(hdr, 0U) == CS_SLOT_MAGIC &&
        hdr[4] == CS_RECORD_VERSION) {
        return PM_CLASS_NEW;
    }
    return PM_CLASS_NONE;
}

/* ---- old format v2 slot parser (duplicated from pre-0.2.157 chain_store.c) - */

static bool pm_parse_old_slot(const uint8_t *buf, uint32_t len, cs_slot_t *out)
{
    uint32_t count;
    uint32_t name_len;
    uint32_t pos;
    uint32_t end;
    uint32_t parsed = 0U;

    if (len < 14U || pm_get32(buf, 0U) != PM_OLD_SLOT_MAGIC ||
        buf[4] != PM_OLD_SLOT_VERSION || pm_get16(buf, 8U) != len ||
        pm_get32(buf, len - 4U) != pm_crc32(buf, len - 4U)) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->magic = PM_OLD_SLOT_MAGIC;
    out->version = PM_OLD_SLOT_VERSION;
    out->crc32 = pm_get32(buf, len - 4U);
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
        uint32_t rec_len = pm_get16(buf, pos);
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
                break;
            }
            memcpy(r->pack_id, buf + o, id_len);
            r->pack_id[id_len] = '\0';
            o += id_len;
            if (o + 4U <= pos + rec_len) {
                r->pack_crc32 = pm_get32(buf, o);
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
                r->q[p] = pm_get16(buf, o + p * 2U);
            }
            r->param_count = (uint8_t)pc;
        }
        pos += rec_len;
        ++parsed;
    }
    out->count = (uint8_t)parsed;
    if ((count == 0U || parsed == count) && pos + 10U <= end &&
        pm_get32(buf, pos) == PM_OLD_SCENE_MAGIC) {
        uint32_t sec_len = pm_get16(buf, pos + 4U);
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
                if (w + dense_len > sec_end ||
                    pm_get16(buf, w) != dense_len ||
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
                        out->scene_q[s][e][uidx[ui][j]] = pm_get16(buf, w);
                        w += 2U;
                    }
                }
            }
        }
    }
    return count == 0U || parsed == count;
}

/* ---- detection / migration state ------------------------------------------- */

static void pm_scan(void)
{
    uint8_t dir[PM_DIR_HDR + PM_DIR_ENTRIES_MAX * PM_DIR_ENTRY];
    int entries = 0;
    uint16_t old_mask = 0U;

    g_avail = false;
    g_avail_valid = true;
    g_pending_mask = 0U;
    if (!P) {
        return;
    }
    /* Never scan flash with a stepped store write queued or in flight: the
     * on-flash directory lags its RAM state (written last), and a compaction
     * mid-step could tear records. Rescan once the queue drains. */
    if (cs_store_busy()) {
        g_avail_valid = false;
        return;
    }
    if (!pm_adopt_dir(dir, &entries)) {
        return;
    }
    /* Collect every slot still in the old format, even if other slots are
     * already converted: migration is resumable after a partial run or
     * power loss, and saving a new-format preset must not hide old slots. */
    for (int slot = 0; slot < (int)CS_MAX_SLOTS; ++slot) {
        uint16_t off;
        uint16_t len;
        uint32_t crc;

        if (!pm_find_entry(dir, entries, slot, &off, &len, &crc)) {
            continue;
        }
        if (pm_classify(off, len, crc) == PM_CLASS_OLD) {
            old_mask |= (uint16_t)(1U << slot);
        }
    }
    if (old_mask != 0U) {
        g_pending_mask = old_mask;
        g_avail = true;
    }
}

void preset_migrate_init(const resona_platform *platform)
{
    P = platform;
    g_avail = false;
    g_avail_valid = false;
    g_pending_mask = 0U;
    g_state = PM_IDLE;
    g_rec_buf = NULL;
    g_slot_buf = NULL;
    g_wait_slot = -1;
}

bool preset_migrate_available(void)
{
    if (!g_avail_valid) {
        pm_scan();
    }
    return g_avail;
}

void preset_migrate_refresh(void)
{
    pm_scan();
}

bool preset_migrate_busy(void)
{
    return g_state != PM_IDLE;
}

void preset_migrate_note_new_preset_saved(void)
{
    /* Invalidate the cached scan; the next query rescans after the queued
     * save commits. Old-format slots in other entries stay migratable. */
    g_avail_valid = false;
}

static void pm_free_buffers(void)
{
    if (g_rec_buf) {
        P->free(g_rec_buf);
    }
    if (g_slot_buf) {
        P->free(g_slot_buf);
    }
    g_rec_buf = NULL;
    g_slot_buf = NULL;
}

static bool pm_alloc_buffers(void)
{
    g_rec_buf = (uint8_t *)P->alloc(PM_RECORD_CAP, 4U);
    g_slot_buf = (cs_slot_t *)P->alloc((uint32_t)sizeof(cs_slot_t), 4U);
    if (!g_rec_buf || !g_slot_buf) {
        pm_free_buffers();
        P->log("rbox95: preset migration: no memory");
        return false;
    }
    return true;
}

static void pm_abort(void)
{
    pm_free_buffers();
    g_state = PM_IDLE;
    g_wait_slot = -1;
    g_avail_valid = false;
}

bool preset_migrate_start(void)
{
    if (!P || g_state != PM_IDLE) {
        return false;
    }
    if (cs_store_busy()) {
        /* Wait for the stepped store queue to drain before scanning flash
         * or converting anything. */
        g_state = PM_WAIT_IDLE;
        P->log("rbox95: preset migration: waiting for store");
        return true;
    }
    pm_scan();
    if (!g_avail || g_pending_mask == 0U) {
        return false;
    }
    if (!pm_alloc_buffers()) {
        return false;
    }
    g_wait_slot = -1;
    g_state = PM_NEED_NEXT;
    P->log("rbox95: preset migration: started");
    return true;
}

void preset_migrate_pump(void)
{
    uint8_t dir[PM_DIR_HDR + PM_DIR_ENTRIES_MAX * PM_DIR_ENTRY];
    int entries = 0;
    int slot = 0;
    uint16_t off;
    uint16_t len;
    uint32_t crc;
    int rc;

    if (!P || (g_state != PM_NEED_NEXT && g_state != PM_WAIT_IDLE)) {
        return;
    }
    if (cs_store_busy()) {
        return; /* one stepped save at a time */
    }
    if (g_state == PM_WAIT_IDLE) {
        pm_scan();
        if (!g_avail || g_pending_mask == 0U) {
            g_state = PM_IDLE;
            return;
        }
        if (!pm_alloc_buffers()) {
            g_state = PM_IDLE;
            return;
        }
        g_wait_slot = -1;
        g_state = PM_NEED_NEXT;
        P->log("rbox95: preset migration: started");
    }
    if (g_wait_slot >= 0) {
        /* cs_save_slot only queued the write; clear the pending bit and
         * move on only once the directory commit actually lands. */
        int result = cs_slot_save_result(g_wait_slot);
        int done_slot = g_wait_slot;

        if (result == CS_SLOT_SAVE_PENDING) {
            /* Store is idle but no verdict: treat as failure so we never
             * clear a slot whose conversion did not commit. */
            result = CS_SLOT_SAVE_FAILED;
        }
        g_wait_slot = -1;
        if (result == CS_SLOT_SAVE_OK) {
            g_pending_mask &= (uint16_t)~(1U << done_slot);
            return;
        }
        P->log("rbox95: preset migration: converted slot write failed, stopping");
        pm_abort(); /* keep remaining old slots; resumable on next run */
        return;
    }
    if (g_pending_mask == 0U) {
        g_state = PM_IDLE;
        pm_free_buffers();
        g_wait_slot = -1;
        g_avail = false;
        g_avail_valid = false;
        P->log("rbox95: preset migration: done, rebooting");
        P->reboot(); /* does not return on the device */
        return;
    }
    while (slot < (int)CS_MAX_SLOTS &&
           (g_pending_mask & (uint16_t)(1U << slot)) == 0U) {
        ++slot;
    }
    if (slot >= (int)CS_MAX_SLOTS) {
        g_pending_mask = 0U;
        return;
    }
    if (!pm_adopt_dir(dir, &entries) ||
        !pm_find_entry(dir, entries, slot, &off, &len, &crc) ||
        P->app_store_read(off, g_rec_buf, len) != RESONA_OK ||
        !pm_parse_old_slot(g_rec_buf, len, g_slot_buf)) {
        P->log("rbox95: preset migration: skipped unreadable old slot");
        g_pending_mask &= (uint16_t)~(1U << slot);
        return;
    }
    /* Normalize legacy truthiness and reject fields the v3 parser does not
     * accept, so a converted record always loads after reboot. */
    g_slot_buf->bypass = g_slot_buf->bypass ? 1U : 0U;
    for (uint32_t e = 0U; e < g_slot_buf->count; ++e) {
        cs_fx_record_t *r = &g_slot_buf->fx[e];

        r->enabled = r->enabled ? 1U : 0U;
        if (r->kind == FX_KIND_FACTORY) {
            if (r->engine < RESONA_ENGINE_GATE || r->engine > RESONA_ENGINE_CAB) {
                P->log("rbox95: preset migration: skipped invalid old effect");
                g_pending_mask &= (uint16_t)~(1U << slot);
                return;
            }
        } else if (r->kind == FX_KIND_PACK) {
            if (r->engine != 0U) {
                P->log("rbox95: preset migration: skipped invalid old pack");
                g_pending_mask &= (uint16_t)~(1U << slot);
                return;
            }
        } else {
            P->log("rbox95: preset migration: skipped invalid old effect kind");
            g_pending_mask &= (uint16_t)~(1U << slot);
            return;
        }
    }
    rc = cs_save_slot(slot, g_slot_buf);
    if (rc == RESONA_OK) {
        g_wait_slot = slot;
        return;
    }
    if (rc == RESONA_ERR_BUSY) {
        return; /* retry once the store queue drains */
    }
    P->log("rbox95: preset migration: could not save converted slot, stopping");
    pm_abort(); /* keep remaining old slots; resumable on next run */
}
