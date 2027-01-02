# Removing the Temporary Preset Migration Code

The old-format preset migration (`MIGRATE PRESETS` Settings row and the boot
reminder) was added temporarily in **0.2.159**. It is isolated in
`src/preset_migrate.c` / `src/preset_migrate.h` and a small set of hooks in
`src/chain.c`; the core store format (`src/chain_store.c`) has no migration
code. The intent is to remove all of it in a later version once old-format
presets no longer need converting.

After removal, old `RCS1` records simply stay on flash untouched and read as
blank slots, exactly as documented in `PRESET-FORMAT.md`. Presets already
converted to `RCS2` are unaffected.

## Backup

A raw 4 KiB app-store backup from the pre-migration box (firmware 1.06, app
`0.2.156`, 12 presets in the old `RCS1` format) is kept at:

```
docs/app-store-backup-old-0.2.156.bin
```

It is the exact `app_store` image (settings region, `RCD1` v2 directory and
`RCS1` slot records). To restore it onto a box, write the 4096 bytes through
the WX raw-store commands (`0x18 SET_STORE_PAGE` in pages of at most 111 bytes
after `0x17 GET_STORE_PAGE` verification), then send `0x19 RELOAD_STORE` and
reboot. With a build that still has the migration code, the restored old
store shows the boot reminder and `MIGRATE PRESETS` row again.

## Steps to remove the migration feature

1. Delete the migration module files:
   - `src/preset_migrate.c`
   - `src/preset_migrate.h`

2. Remove the source entry from `resona.project.json`:
   - delete `"src/preset_migrate.c"` from `sources`.

3. Inspect `src/chain.c` for every item marked `TEMPORARY` / `preset_migrate`
   and undo these hooks:

   - **Include** at the top: remove
     `#include "preset_migrate.h" /* TEMPORARY preset-data migration */`.

   - **Settings enum** (`SETTING_*`): remove `SETTING_MIGRATE` from the last
     line, leaving `...(SETTING_RELOAD, SETTING_RESTART, SETTING_COUNT)`.
     Remove `"MIGRATE PRESETS"` from `g_setting_names`.

   - **Settings value** in `format_setting_values()`: remove the
     `snprintf(values[SETTING_MIGRATE], ... preset_migrate_busy() ...)` line.

   - **Settings row list**: delete the `settings_row_count()` helper and the
     dynamic loop in `build_settings_rows()`, restoring:
     ```c
     static uint8_t build_settings_rows(box_ui_row_t rows[BOX_UI_MAX_ROWS],
                                        char values[BOX_UI_MAX_ROWS][16])
     {
         format_setting_values(values);
         for (uint8_t i = 0U; i < SETTING_COUNT; ++i) {
             set_row(rows, i, g_setting_names[i], values[i],
                     i != SETTING_FIRMWARE && i != SETTING_BOX_VERSION &&
                     i != SETTING_BLE_MIDI && i != SETTING_CPU_MEM &&
                     i != SETTING_SOLO);
         }
         return SETTING_COUNT;
     }
     ```
     In `handle_input()` (settings selector turn), change
     `settings_row_count()` back to `SETTING_COUNT`.

   - **Preset save hook** in `save_current_preset()`: remove
     `preset_migrate_note_new_preset_saved();`.

   - **Entering Settings** in `primary_action()` (`case MAIN_GLOBAL`):
     remove `preset_migrate_refresh();`.

   - **Settings action** in `primary_action()` (`BOX_VIEW_SETTINGS`):
     remove the `else if (g_settings_selected == SETTING_MIGRATE) { ... }`
     branch that calls `preset_migrate_start()` and shows
     `"MIGRATING PRESETS"`.

   - **Boot init** in `app_init()`: remove `preset_migrate_init(P);`.

   - **Boot reminder** at the end of `app_init()`: remove the
     `if (preset_migrate_available()) { show_toast("Go to settings to migrate
     your presets."); }` block.

   - **Timer step** in `app_event()` (`TIMER_STORE` branch): remove
     `preset_migrate_pump();`.

   - **Event freeze** in `app_event()`: remove the
     `if (preset_migrate_busy()) { return; }` block.

   - **Heap budget** in `kApp`: change `8192U` back to `0U`
     (`0U, 0U, /* state_size, heap_bytes */`) because the migration module's
     two temporary 2048-byte `P->alloc()` buffers were the only heap user.
     If another feature starts using `P->alloc`, keep whatever budget it
     needs instead.

4. Update documentation:
   - Remove the `Temporary migration option (0.2.159)` section and
     `0.2.159` migration notes from `PRESET-FORMAT.md` (or leave them as
     historical notes while deleting the removal references).
   - Remove the **MIGRATE PRESETS** paragraph from the Complete Manual and add
     a Changes line for the removal version in `manual.md`.
   - No web editor changes are needed; the WX protocol has no migration
     command and `editor/index.html` is untouched by this feature.

5. Bump the version in `resona.project.json` (patch-level, as for every
   change), build and test:

   ```sh
   LAB="/Applications/ResonaLab.app/Contents/MacOS/resona-lab"
   "$LAB" app build .
   "$LAB" app install .
   ```

   Confirm a successful build and check:

   - `grep -rn "preset_migrate\|SETTING_MIGRATE\|TEMPORARY" src/` returns
     nothing.
   - Settings ends with **RELOAD EFFECTS / RESTART DEVICE** again; there is no
     **MIGRATE PRESETS** row or boot reminder.
   - Existing new-format (`RCS2`) presets still load and save; old `RCS1`
     records (if any remain) read as blank slots and are left untouched on
     flash until that slot is saved.
   - `docs/resona/` is untouched (the SDK docs are read-only to the project);
     this removal note and the backup live under `docs/` directly.
