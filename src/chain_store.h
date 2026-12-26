/* RBOX95 App-owned settings and preset slots. GPL-3.0 licensed.
 *
 * On-flash format v2 (fresh start, no migration from v1):
 *   offset 0    settings, 128 bytes at documented byte offsets, crc32 @124
 *   offset 128  directory: 16-byte header (magic 'RCD1', version, capacity,
 *               crc32 of the entries) + CS_MAX_SLOTS 16-byte entries
 *               {u16 offset, u16 length, u32 crc32, u8 state, u8 version, pad}
 *   payload area  slot payloads: variable-length records (magic 'RCS1'):
 *               header, name, then per-effect records {u16 rec_len, fields,
 *               pack id + crc for packs only, u16 params[param_count]},
 *               then an optional scenes section ('RSC1', SCENES-SPEC.md),
 *               crc32 last. Directory is written last as the commit point.
 * The directory holds CS_MAX_SLOTS preset entries plus one catalog entry
 * (index CS_MAX_SLOTS) holding the user-supplied pack ID catalog blob
 * (magic 'RCC1', up to CS_USER_CATALOG_MAX name->id pairs), so user IDs
 * share the payload pool with presets without reducing the preset count.
 * A v2 store written before the catalog existed has 12 directory entries;
 * the first catalog save expands it to 13 via compaction (presets kept).
 * Records are serialized explicitly (little-endian); the structs below are
 * RAM-side only. Future fields append inside records (readers skip unknown
 * tail bytes via rec_len / ignore reserved settings bytes). */
#ifndef CHAIN_STORE_H
#define CHAIN_STORE_H

#include <stdbool.h>
#include <stdint.h>

#include <resona/platform.h>

#include "chain_graph.h"

#define CS_MAX_SLOTS 12U
#define CS_SETTINGS_BYTES 128U /* settings region size at offset 0 */
#define CS_USER_CATALOG_MAX 20U

#define CS_SETTINGS_MAGIC 0x33484352U /* 'RCH3' */
#define CS_DIR_MAGIC      0x31444352U /* 'RCD1' */
#define CS_SLOT_MAGIC     0x31534352U /* 'RCS1' */
#define CS_CATALOG_MAGIC  0x31434352U /* 'RCC1' */
#define CS_SCENE_MAGIC    0x31435352U /* 'RSC1': optional scenes section in a slot record */
#define CS_SCENE_COUNT    4U /* optional scenes S2..S5 (index 0 = S2) */
#define CS_FORMAT_VERSION 2U
#define CS_RECORD_VERSION CS_FORMAT_VERSION

typedef struct cs_settings {
    uint32_t magic;
    uint8_t version;
    uint8_t active_slot;
    uint8_t bypass;
    uint8_t enc2_valid;
    uint8_t enc2_fx;
    uint8_t enc2_param;
    uint8_t actions[2];
    uint8_t map_valid;
    uint8_t map_kind;
    uint8_t map_row;
    uint8_t usb_mode; /* bit0: 1 = USB capture stereo wet, 0 = wet/dry split
                       * (the default; also every pre-toggle record's value);
                       * bit1: legacy mute-wet flag, no longer persisted
                       * (ignored on load, written 0; MUTE MODE always boots OFF) */
    uint8_t solo_active; /* 1: boot into reboot-solo (Settings > SOLO EFFECT) */
    uint32_t solo_entry; /* RESONA_ENTRY(PACK, pool) of the solo effect */
    uint8_t solo_has_snapshot; /* 1: a chain snapshot is stored for restore */
    uint32_t crc32;
} cs_settings_t;

typedef struct cs_fx_record {
    uint8_t kind;
    uint8_t engine;
    uint8_t variant;
    uint8_t enabled;
    uint8_t model;
    uint8_t param_count;
    uint16_t q[CG_MAX_PARAMS];
    char pack_id[CG_PACK_ID_BYTES + 1U];
    uint32_t pack_crc32;
} cs_fx_record_t;

typedef struct cs_slot {
    uint32_t magic;
    uint8_t version;
    uint8_t count;
    uint8_t bypass;
    uint8_t reserved;
    char name[16];
    uint32_t crc32;
    cs_fx_record_t fx[CG_MAX_FX];
    /* Optional scenes S2..S5, RAM-side logical form: full absolute values
     * per scene (initialized from the base fx records, then dense union
     * values applied). Serialized as the union section; see SCENES-SPEC.md. */
    uint8_t scene_present[CS_SCENE_COUNT];
    uint8_t scene_enabled[CS_SCENE_COUNT][CG_MAX_FX];
    uint16_t scene_q[CS_SCENE_COUNT][CG_MAX_FX][CG_MAX_PARAMS];
} cs_slot_t;

/* One user-supplied catalog pair: display name (matched case-insensitively
 * against a pack entry's raw name or picker label) -> reverse-DNS pack ID. */
typedef struct {
    char name[24];
    char id[61];
} cs_catalog_entry_t;

void cs_init(const resona_platform *platform);
int cs_slot_count(void);
/* Stepped flash writes: one app_store_write takes ~100 ms on the device
 * and an event may use 200 ms, so cs_save_* only validate, serialize and
 * queue; chain.c drives cs_pump() from a periodic timer event, one
 * write step per call. cs_store_busy() is true while writes are queued
 * or in flight (reboot-after-save and raw store-page writes must wait
 * for it to go false). Validation errors (ERR_ARG/ERR_FULL/ERR_BUSY)
 * are still returned synchronously by the cs_save_* calls. */
bool cs_store_busy(void);
void cs_pump(void);
bool cs_load_settings(cs_settings_t *out);
int cs_save_settings(const cs_settings_t *in);
bool cs_load_slot(int slot, cs_slot_t *out);
int cs_save_slot(int slot, const cs_slot_t *in);
/* The solo snapshot: a slot-format record in its own directory entry.
 * Retained for on-flash compatibility with stores written by older
 * builds; chain.c no longer saves or loads it (reboot-solo reloads the
 * stored preset — auto-discard, 0.2.78). */
bool cs_load_snapshot(cs_slot_t *out);
int cs_save_snapshot(const cs_slot_t *in);
/* Returns the number of entries loaded (0 = none stored/invalid). */
int cs_load_user_catalog(cs_catalog_entry_t *out, int max_out);
/* Replaces the whole user catalog. RESONA_OK / ERR_ARG / ERR_FULL / storage rc. */
int cs_save_user_catalog(const cs_catalog_entry_t *entries, int count);

#endif /* CHAIN_STORE_H */
