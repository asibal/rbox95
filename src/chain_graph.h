/*
 * RBOX95 effect chain model and audio graph (GPL-3.0).
 *
 * The chain is g_fx[0..g_fx_count-1] in play order. Instances are created through the
 * platform's App-owned effect API; parameters live in the App's own cache because there
 * is no parameter getter for a handle.
 */
#ifndef CHAIN_GRAPH_H
#define CHAIN_GRAPH_H

#include <stdbool.h>
#include <stdint.h>

#include <resona/platform.h>

#define CG_MAX_FX     8U
#define CG_MAX_PARAMS 16U
#define CG_PACK_ID_BYTES 60U
#define CG_PACK_AUTO_MODEL 255U

enum { FX_KIND_FACTORY = 1, FX_KIND_PACK = 2 };

typedef struct fx_t {
    resona_effect_handle handle;      /* 0 = missing/failed placeholder */
    uint8_t kind;                     /* FX_KIND_* */
    uint8_t engine;                   /* RESONA_ENGINE_* for factory */
    uint8_t variant;                  /* Gate: 1 = Auto Gate */
    uint8_t enabled;
    uint8_t model;                    /* model index 0..29, or 255 = auto */
    uint8_t param_count;              /* from effect_info, capped to CG_MAX_PARAMS */
    uint8_t missing;                  /* stored pack could not be created */
    uint8_t fault;                    /* effect_info.fault, 0 = healthy */
    float values[CG_MAX_PARAMS];      /* App-owned cache, seeded from .def */
    char name[61];                    /* stable copy of effect_info.name */
    char pack_version[24];            /* effect_info.package_version (RPK) */
    char pack_id[CG_PACK_ID_BYTES + 1U]; /* persistence identity for packs */
    uint32_t pack_entry;              /* effect_info.entry (pool entry used) */
    /* Stored Q values kept while the effect is a missing placeholder
     * (handle 0, no metadata to convert with): reapplied verbatim when
     * the effect can be created again, and written back on save. */
    uint16_t missing_q[CG_MAX_PARAMS];
    uint8_t missing_q_count;
} fx_t;

extern fx_t g_fx[CG_MAX_FX];
extern uint8_t g_fx_count;

void cg_init(const resona_platform *platform);
bool cg_has_entry_pack_id(void);
int cg_entry_pack_id(uint32_t entry, char *id, uint32_t cap);

/* Create an instance (not inserted). Values are seeded from the parameter defaults.
 * On failure *fx is left zeroed (handle 0), never aliased to a live handle. */
int cg_create_factory(fx_t *fx, uint32_t engine, uint32_t model, uint32_t variant);
int cg_create_pack(fx_t *fx, const char *id, uint32_t crc);
int cg_create_pack_version(fx_t *fx, const char *id, const char *version, uint32_t crc);
/* Destroys the instance; the handle is cleared only on success (a refused
 * destroy leaves it set so the caller can retry after unrouting). */
int cg_destroy_item(fx_t *fx);

/* Refresh name/count/fault from effect_info; keeps the App's enabled flag. */
void cg_refresh(fx_t *fx);
int cg_seed_values(fx_t *fx);
/* Pushes the cache to the instance, writing each quantized value back. */
int cg_apply_values(fx_t *fx);

int cg_param_info(const fx_t *fx, uint32_t index, resona_effect_param *out);
float cg_param_value(const fx_t *fx, uint32_t index);
bool cg_param_norm(const fx_t *fx, uint32_t index, float *norm);
int cg_param_set_value(fx_t *fx, uint32_t index, float value);
int cg_param_set_norm(fx_t *fx, uint32_t index, float norm);
int cg_param_nudge(fx_t *fx, uint32_t index, int delta);

/* Chain edits. cg_insert_item does not touch the graph; call cg_rebuild afterwards. */
int cg_insert_item(const fx_t *item, uint8_t at);
int cg_remove_at(uint8_t at);
void cg_move_item(uint8_t from, uint8_t to);

/* USB capture mode: stereo wet on both channels, or split (wet ch.1 / dry
 * ch.2). Takes effect at the next cg_rebuild/cg_commit_dry. */
void cg_set_usb_stereo(bool stereo);

/* Mute the chain tail at the device output (USB/Bluetooth monitoring stays).
 * Takes effect at the next cg_rebuild/cg_commit_dry. Capture is unaffected:
 * in split mode the wet tail still goes to capture ch.1 and dry to ch.2. */
void cg_set_mute_wet(bool mute);

/* Rebuild and commit routes. bypass plays Guitar -> Output only; USB capture
 * (see graph_sources) follows cg_set_usb_stereo — stereo wet is MAIN, split
 * wet is the chain tail — both dry when bypassed. */
int cg_rebuild(bool bypass);
/* Parallel preset effect pair: PARALLEL is the 1-based block number of the
 * earlier effect; blocks PARALLEL and PARALLEL+1 run in parallel from the
 * preceding signal and mix (PARALLEL_MIX percent to the earlier branch, the
 * rest to the later) into the next enabled effect or the chain tail. block=0
 * is off; both effects must exist and be enabled, otherwise the serial chain
 * is used unchanged. */
void cg_set_parallel(uint8_t block, uint8_t mix);
uint8_t cg_parallel_block(void);
uint8_t cg_parallel_mix(void);
/* Same as cg_rebuild with an explicit parallel pair (used while a preset load
 * is still uncommitted; the active pair is only changed on success). */
int cg_rebuild_parallel(bool bypass, uint8_t block, uint8_t mix);
int cg_commit_dry(void);
/* Commit dry, then destroy every live instance and empty the chain. On a
 * failed dry commit the live graph (and chain) is left untouched and the
 * error is returned: destroying routed instances would be refused. */
int cg_clear_chain(void);

/* Create a replacement instance at index with a new model/variant, then commit and destroy
 * the old handle (create-before-destroy, so a failure leaves the old effect playing).
 * bypass keeps a bypassed chain bypassed across the recreate. */
int cg_recreate(uint8_t index, uint32_t model, uint32_t variant, bool bypass);

#endif /* CHAIN_GRAPH_H */
