/* Temporary boot migration of old-format ('RCS1' v2) preset slot records to
 * the current 'RCS2' v4 record format.
 *
 * This module is intentionally isolated so it is easy to remove in a future
 * update: it duplicates the old RCS1 parser and raw directory reader and talks
 * to the store only through the public chain_store API (cs_save_slot /
 * cs_load_slot / cs_store_busy). It runs once at boot, allocates its temporary
 * buffers only when old records actually exist, and frees them when done.
 *
 * Removal checklist:
 *   - delete src/preset_migrate.c and src/preset_migrate.h
 *   - remove the "preset migration" hooks in src/chain.c
 *   - change kApp heap_bytes back to 0U in src/chain.c
 *   - remove "src/preset_migrate.c" from resona.project.json
 *   - update PRESET-FORMAT.md and manual.md
 */
#ifndef PRESET_MIGRATE_H
#define PRESET_MIGRATE_H

#include <stdbool.h>

#include <resona/platform.h>

/* Remember the platform pointer (call once from app_init after cs_init). */
void preset_migrate_init(const resona_platform *platform);

/* Scan flash at boot for valid old-format ('RCS1' v2) preset slots. Allocates
 * temporary work buffers only when at least one old slot is found. Returns
 * true when a migration job is pending. */
bool preset_migrate_start(void);

/* True while the boot migration job is pending (input is held off briefly). */
bool preset_migrate_busy(void);

/* Step the job once per TIMER_STORE tick after cs_pump(): converts one slot,
 * verifies each queued save after it commits, and ignores any bad slot
 * without saving it. Returns true exactly once when the job finishes and at
 * least one preset was migrated; all temporary memory is freed before
 * returning, whether anything migrated or not. */
bool preset_migrate_pump(void);

#endif /* PRESET_MIGRATE_H */
