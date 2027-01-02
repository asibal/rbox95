/* RBOX95 App-owned settings and preset slots. GPL-3.0 licensed.
 *
 * App store layout (4 KiB on the device):
 *   offset 0    settings, 128 bytes at documented byte offsets, crc32 @124
 *   offset 128  directory: 16-byte header (magic 'RCD1', version 2, capacity,
 *               crc32 of the entries) + CS_MAX_SLOTS 16-byte entries
 *               {u16 offset, u16 length, u32 crc32, u8 state, u8 version, pad}.
 *               Directory geometry/version is unchanged by preset format v3.
 *   payload area  slot payloads: variable-length records (magic 'RCS2',
 *               see PRESET-FORMAT.md), then the user catalog blob and the
 *               extension record. Directory is written last on every save as
 *               the commit point.
 * The directory holds CS_MAX_SLOTS preset entries plus one catalog entry
 * (index CS_MAX_SLOTS) holding the user-supplied pack ID catalog blob
 * (magic 'RCC1', up to CS_USER_CATALOG_MAX name->id pairs), so user IDs
 * share the payload pool with presets without reducing the preset count.
 * A store written before the catalog existed has 12 directory entries;
 * the first catalog save expands it to 13 via compaction (presets kept).
 *
 * Preset record format v3 ('RCS2') is a Greenfield section envelope: a
 * fixed record header (magic, version, bypass, name, total length), then a
 * table of length-prefixed, typed sections, then a whole-record CRC32.
 * Sections currently defined: FX ('RFX1', the effect chain) and optional
 * SCENES ('RSN1', S2-S5 union encoding). Unknown section types are skipped
 * by their length, leaving the format ready for additive features (e.g. a
 * future PRESET_SETTINGS section). Old format v2 slot records ('RCS1') are
 * not parsed: the slot reads as an empty/blank preset, and the old bytes
 * stay untouched on flash until that preset is saved in the new format.
 * Records are serialized explicitly (little-endian); the structs below are
 * RAM-side only. */
#ifndef CHAIN_STORE_H
#define CHAIN_STORE_H

#include <stdbool.h>
#include <stdint.h>

#include <resona/platform.h>

#include "chain_graph.h"

#define CS_MAX_SLOTS 12U
#define CS_SETTINGS_BYTES 128U /* settings region size at offset 0 */
#define CS_USER_CATALOG_MAX 20U
#define CS_MIDI_MAP_MAX 20U
#define CS_MIDI_MAP_PARAM_TOGGLE 0xFFU /* param_index sentinel: toggle the effect on/off */

#define CS_SETTINGS_MAGIC 0x33484352U /* 'RCH3' */
#define CS_DIR_MAGIC      0x31444352U /* 'RCD1' */
#define CS_SLOT_MAGIC     0x32534352U /* 'RCS2': preset record envelope */
#define CS_CATALOG_MAGIC  0x31434352U /* 'RCC1' */
#define CS_EXT_MAGIC      0x31584552U /* 'REX1': generic extension wrapper */
#define CS_MIDI_MAP_MAGIC 0x314D4352U /* 'RCM1': custom MIDI control map feature */
#define CS_SEC_FX_MAGIC   0x31584652U /* 'RFX1': FX section */
#define CS_SEC_SCENES_MAGIC 0x314E5352U /* 'RSN1': optional scenes section */
#define CS_SEC_SETTINGS_MAGIC 0x31545350U /* 'PST1': optional preset settings */
#define CS_SCENE_COUNT    4U /* optional scenes S2..S5 (index 0 = S2) */
#define CS_PRESET_SETTINGS_MAX 192U /* PST1 payload bytes */
#define CS_PRESET_SETTING_SCENE_FADE_SPEED 1U /* SCENE_FADE_SPEED key id (u16 7-bit LE ms) */
#define CS_PRESET_SETTING_PARALLEL 2U /* PARALLEL key id (u8 block number 1..7) */
#define CS_PRESET_SETTING_PARALLEL_MIX 3U /* PARALLEL_MIX key id (u8 percent 1..100) */
#define CS_SETTINGS_VERSION 2U /* settings region format (unchanged) */
#define CS_DIR_VERSION    2U   /* directory format (unchanged) */
#define CS_RECORD_VERSION 3U   /* preset record format ('RCS2' envelope) */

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
    /* Optional preset settings payload (PST1 v2): repeated
     * {u8 key_id, u8 value_len, u8 value[value_len]} entries, all bytes
     * 7-bit safe. settings_len == 0 means no settings section. */
    uint8_t settings[CS_PRESET_SETTINGS_MAX];
    uint8_t settings_len;
} cs_slot_t;

/* One user-supplied catalog pair: display name (matched case-insensitively
 * against a pack entry's raw name or picker label) -> reverse-DNS pack ID. */
typedef struct {
    char name[24];
    char id[61];
} cs_catalog_entry_t;

/* One user-supplied custom MIDI CC binding. The target effect is identified
 * by kind/engine (factory) or by effect_hash of pack_id (pack), so it follows
 * the effect across presets and chain reordering. effect_label and param_name
 * are stored for display and for parameter lookup when pack metadata moves. */
typedef struct {
    uint8_t cc;            /* 0..127 */
    uint8_t mode;          /* 0 = normalized, 1 = direct */
    uint8_t preset;        /* 0 = all presets, 1..CS_MAX_SLOTS */
    uint8_t param_index;   /* 0..CG_MAX_PARAMS-1 */
    uint8_t kind;          /* FX_KIND_FACTORY / FX_KIND_PACK */
    uint8_t engine;        /* factory engine, 0 for packs */
    uint32_t effect_hash;  /* FNV-1a of pack_id, 0 for factory */
    char effect_label[24];
    char param_name[16];
} cs_midi_map_entry_t;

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
/* Outcome of the newest queued slot write for `slot`: CS_SLOT_SAVE_OK once
 * the directory commit lands, CS_SLOT_SAVE_FAILED if preparation/payload/
 * directory write dropped it, CS_SLOT_SAVE_PENDING while queued or before
 * any write. */
#define CS_SLOT_SAVE_PENDING 0
#define CS_SLOT_SAVE_OK 1
#define CS_SLOT_SAVE_FAILED (-1)
int cs_slot_save_result(int slot);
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

/* Custom MIDI controls live in the legacy snapshot extension directory entry
 * (index CS_SNAPSHOT_IDX), wrapped in CS_EXT_MAGIC + a feature magic;
 * register the feature magic during app init and a future build that no
 * longer supports it prunes the orphaned extension on the next Settings
 * save. */
void cs_register_extension(uint32_t feature_magic);
/* Generic Preset Settings TLV validation (empty payload is valid/blank). */
bool cs_preset_settings_valid(const uint8_t *data, uint32_t len);
int cs_load_midi_map(cs_midi_map_entry_t *out, int max_out);
int cs_save_midi_map(const cs_midi_map_entry_t *entries, int count);

#endif /* CHAIN_STORE_H */
