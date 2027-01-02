/* TEMPORARY BOOT MIGRATION: old-format ('RCS1', format v2) preset slot
 * records to the current 'RCS2' v4 record format. See preset_migrate.h for
 * the removal checklist and lifecycle. */
#include "preset_migrate.h"

#include <resona/libc.h>

#include "chain_store.h"

#define PM_DIR_OFFSET      128U
#define PM_DIR_HDR         16U
#define PM_DIR_ENTRY       16U
#define PM_DIR_ENTRIES_MAX (CS_MAX_SLOTS + 2U)
#define PM_RECORD_CAP      2048U /* old chain_store CS_RECORD_BUF */

#define PM_OLD_SLOT_MAGIC   0x31534352U /* 'RCS1' */
#define PM_OLD_SLOT_VERSION 2U
#define PM_OLD_SCENE_MAGIC  0x31435352U /* 'RSC1' */

enum { PM_IDLE = 0, PM_NEED_NEXT };

static const resona_platform *P;
static uint16_t g_pending_mask;
static uint8_t g_state;
static uint8_t *g_rec_buf;
static cs_slot_t *g_slot_buf;
static int g_wait_slot = -1;
static bool g_migrated_any;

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

/* True when the slot record is a valid old-format ('RCS1' v2) record: whole-
 * record CRC matches both the trailing CRC and the directory entry CRC. */
static bool pm_is_old_record(uint32_t off, uint32_t len, uint32_t entry_crc)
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
        return false;
    }
    if (pm_get32(hdr, 0U) != PM_OLD_SLOT_MAGIC ||
        hdr[4] != PM_OLD_SLOT_VERSION || pm_get16(hdr, 8U) != len) {
        return false;
    }
    remaining = len - 4U;
    while (remaining > 0U) {
        uint32_t n = remaining > sizeof(chunk) ? (uint32_t)sizeof(chunk) :
                                                 remaining;

        if (P->app_store_read(off + pos, chunk, n) != RESONA_OK) {
            return false;
        }
        crc = pm_crc_update(crc, chunk, n);
        pos += n;
        remaining -= n;
    }
    if (P->app_store_read(off + len - 4U, tail, sizeof(tail)) != RESONA_OK) {
        return false;
    }
    computed = ~crc;
    return pm_get32(tail, 0U) == computed && computed == entry_crc;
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
            /* Old RCS1 pack records carried a 4-byte pack_crc32 here; the
             * current RCS2 v4 record identifies packs by pack_id only, so
             * skip it if present. */
            if (o + 4U <= pos + rec_len) {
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
                    for (uint32_t j = 0U; j < un[ui]; ++j) {
                        out->scene_q[s][e][uidx[ui][j]] = pm_get16(buf, w);
                        w += 2U;
                    }
                }
            }
        }
    }
    return count == 0U || parsed == count;
}

/* Normalize legacy truthiness and reject fields the current v4 parser does
 * not accept, so a converted record always loads. */
static bool pm_validate_old_slot(cs_slot_t *slot)
{
    slot->bypass = slot->bypass ? 1U : 0U;
    slot->reserved = 0U;
    for (uint32_t e = 0U; e < slot->count; ++e) {
        cs_fx_record_t *r = &slot->fx[e];

        r->enabled = r->enabled ? 1U : 0U;
        if (r->kind == FX_KIND_FACTORY) {
            if (r->engine < RESONA_ENGINE_GATE || r->engine > RESONA_ENGINE_CAB) {
                return false;
            }
        } else if (r->kind == FX_KIND_PACK) {
            if (r->engine != 0U) {
                return false;
            }
        } else {
            return false;
        }
    }
    return true;
}

/* ---- boot migration state --------------------------------------------------- */

static void pm_free_buffers(void)
{
    if (P) {
        if (g_rec_buf) {
            P->free(g_rec_buf);
        }
        if (g_slot_buf) {
            P->free(g_slot_buf);
        }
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
        P->log("rbox95: preset migration: no memory, ignored");
        return false;
    }
    return true;
}

static uint16_t pm_scan_old(void)
{
    uint8_t dir[PM_DIR_HDR + PM_DIR_ENTRIES_MAX * PM_DIR_ENTRY];
    int entries = 0;
    uint16_t old_mask = 0U;

    if (!P || !pm_adopt_dir(dir, &entries)) {
        return 0U;
    }
    for (int slot = 0; slot < (int)CS_MAX_SLOTS; ++slot) {
        uint16_t off;
        uint16_t len;
        uint32_t crc;

        if (!pm_find_entry(dir, entries, slot, &off, &len, &crc)) {
            continue;
        }
        if (pm_is_old_record(off, len, crc)) {
            old_mask |= (uint16_t)(1U << slot);
        }
    }
    return old_mask;
}

void preset_migrate_init(const resona_platform *platform)
{
    P = platform;
    g_pending_mask = 0U;
    g_state = PM_IDLE;
    g_rec_buf = NULL;
    g_slot_buf = NULL;
    g_wait_slot = -1;
    g_migrated_any = false;
}

bool preset_migrate_start(void)
{
    uint16_t old_mask;

    if (!P || g_state != PM_IDLE) {
        return false;
    }
    old_mask = pm_scan_old();
    if (old_mask == 0U) {
        return false; /* common case: no allocation, no background work */
    }
    if (!pm_alloc_buffers()) {
        return false;
    }
    g_pending_mask = old_mask;
    g_wait_slot = -1;
    g_migrated_any = false;
    g_state = PM_NEED_NEXT;
    P->log("rbox95: preset migration: started");
    return true;
}

bool preset_migrate_busy(void)
{
    return P && g_state != PM_IDLE;
}

bool preset_migrate_pump(void)
{
    uint8_t dir[PM_DIR_HDR + PM_DIR_ENTRIES_MAX * PM_DIR_ENTRY];
    int entries = 0;
    int slot = 0;
    uint16_t off;
    uint16_t len;
    uint32_t crc;
    int rc;

    if (!P || g_state != PM_NEED_NEXT) {
        return false;
    }
    if (cs_store_busy()) {
        return false; /* one stepped save at a time */
    }
    if (g_wait_slot >= 0) {
        /* The write only queued successfully; verify the committed record
         * actually loads in the current format before counting it. */
        int done_slot = g_wait_slot;

        g_wait_slot = -1;
        if (cs_load_slot(done_slot, g_slot_buf)) {
            g_migrated_any = true;
            {
                char line[64];

                snprintf(line, sizeof(line),
                         "rbox95: preset migration: slot %d converted",
                         done_slot);
                P->log(line);
            }
        } else {
            P->log("rbox95: preset migration: ignored unsaved slot");
        }
        g_pending_mask &= (uint16_t)~(1U << done_slot);
        return false;
    }
    if (g_pending_mask == 0U) {
        bool any = g_migrated_any;

        g_state = PM_IDLE;
        pm_free_buffers();
        g_wait_slot = -1;
        g_pending_mask = 0U;
        g_migrated_any = false;
        if (any) {
            P->log("rbox95: preset migration: done");
        } else {
            P->log("rbox95: preset migration: done, nothing migrated");
        }
        return any;
    }
    while (slot < (int)CS_MAX_SLOTS &&
           (g_pending_mask & (uint16_t)(1U << slot)) == 0U) {
        ++slot;
    }
    if (slot >= (int)CS_MAX_SLOTS) {
        g_pending_mask = 0U;
        return false;
    }
    /* Bad/unsupported old records are ignored (never saved) and the job moves
     * on to the next slot on the following timer tick. */
    if (!pm_adopt_dir(dir, &entries) ||
        !pm_find_entry(dir, entries, slot, &off, &len, &crc) ||
        !pm_is_old_record(off, len, crc) ||
        P->app_store_read(off, g_rec_buf, len) != RESONA_OK ||
        !pm_parse_old_slot(g_rec_buf, len, g_slot_buf) ||
        !pm_validate_old_slot(g_slot_buf)) {
        P->log("rbox95: preset migration: ignored unreadable/invalid old slot");
        g_pending_mask &= (uint16_t)~(1U << slot);
        return false;
    }
    rc = cs_save_slot(slot, g_slot_buf);
    if (rc == RESONA_OK) {
        g_wait_slot = slot;
        return false;
    }
    if (rc == RESONA_ERR_BUSY) {
        return false; /* retry once the store queue drains */
    }
    P->log("rbox95: preset migration: ignored slot that could not be saved");
    g_pending_mask &= (uint16_t)~(1U << slot);
    return false;
}
