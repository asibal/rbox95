/* TEMPORARY: one-time migration of old-format ('RCS1') preset slots to the
 * current 'RCS2' record format.
 *
 * This feature is intentionally isolated in this module. It duplicates the
 * old RCS1 parser and talks to the store through the public chain_store API
 * (cs_save_slot / cs_store_busy / cs_pump) so it can be removed later without
 * leaving compatibility code in the core store implementation.
 *
 * Removal checklist:
 *   - delete src/preset_migrate.c and src/preset_migrate.h
 *   - remove the preset_migrate hooks in src/chain.c (marked "temporary
 *     migration") and the source entry in resona.project.json
 */
#ifndef PRESET_MIGRATE_H
#define PRESET_MIGRATE_H

#include <stdbool.h>

#include <resona/platform.h>

/* Remember the platform pointer (call once from app_init after cs_init). */
void preset_migrate_init(const resona_platform *platform);

/* True while the stored directory holds at least one valid old-format
 * ('RCS1') slot record (converted new-format slots do not hide remaining old
 * ones, so an interrupted migration resumes). Results are cached; call
 * preset_migrate_refresh() to re-scan the store once the store queue is idle. */
bool preset_migrate_available(void);
void preset_migrate_refresh(void);

/* Start converting all old-format slots (stepped from preset_migrate_pump).
 * Returns false when migration is unavailable or its work buffers cannot be
 * allocated. On completion the device reboots into the migrated store. */
bool preset_migrate_start(void);

/* Call once per TIMER_STORE tick after cs_pump(): queues the next converted
 * slot once the store is idle, waits for its queued write to commit before
 * clearing its pending bit, and reboots the device when all are done. */
void preset_migrate_pump(void);

/* True from preset_migrate_start() until completion/abort; core input and
 * other events are ignored while active. */
bool preset_migrate_busy(void);

/* Invalidate the cached scan after a preset save; remaining old-format slots
 * stay migratable once the queued write commits. */
void preset_migrate_note_new_preset_saved(void);

#endif /* PRESET_MIGRATE_H */
