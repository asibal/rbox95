# Bug Report / Firmware Update Request: Updating a Bundled App Pack Creates a Duplicate Pool Entry Instead of Replacing It

## Summary

When an updated Box App bundle containing a changed App-owned algorithm pack is installed
through Resona Lab / Creator Lab (the normal app+bundle path), the Box adds the new pack as a
second entry in the shared pack pool. It does not replace the existing entry with the same
pack ID. The superseded entry remains in storage, consuming pool space and creating duplicate
pack identities/names. This requires manual cleanup and can cause preset load failures.

Expected behavior: updating a bundled effect should update the same pack entry (or atomically
retire the old one), leaving one entry for that pack ID and preserving preset usability.

## Environment

- Device: Resona Box, firmware **1.06**
- App: RBOX95 **1.0.15** (`org.tonio.rbox95`, API 1)
- App-owned algorithms: eight Micro packs
  (`org.tonio.rbox95.fx.gain`, `.eq`, `.delay`, `.reverb`, `.room`, `.chorus`, `.flanger`,
  `.tremolo`)
- SDK: **1.1.0**
- Resona Lab CLI/app: **1.0.1**
- Install path: full app + bundled algorithms package (Resona Lab app install /
  `resona-lab app prepare-install .` → `install-plan`; Creator Lab release package uses the
  same bundle format)

## Steps to Reproduce

1. Have RBOX95 installed on the Box with the bundled effects previously installed, including
   Micro Room `0.3.1`.
2. Update Micro Room's version to `0.3.2` (in this test, only the version string changed; no
   DSP or parameter-layout change) and rebuild/prepare the app package with its bundled
   algorithms.
3. Install the updated app + bundle through Resona Lab (not plain `resona-lab app install .`,
   which installs only the app and leaves packs untouched).
4. Inspect the shared pool on the Box with `resona-lab storage view --request '{}'`.

## Actual Result

The Box contains both the old and new Micro Room entries:

| Pool id | Category | Name | Version | CRC32 | used_by | can_delete |
|---|---|---|---|---|---|---|
| 100 | effects | Micro Room | 0.3.1 | 2684070995 | `[]` | true |
| 114 | effects | Micro Room | 0.3.2 | 3168974190 | `[]` | true |

All other bundled Micro packs whose bytes/CRC did not change remained as a single entry
(`0.3.1`, pool ids 94–99 and 111). Only the changed pack produced an extra entry.

The same behavior has been observed for other bundled pack updates: the superseded entry stays
in the device pool alongside the new one. The old entry is not automatically removed even when
it is unreferenced (`used_by: []`).

## Expected Result

Installing an updated bundle should leave **one** entry for Micro Room (`0.3.2`, or the
updated pack identity), replacing or safely retiring the `0.3.1` entry. Unchanged packs remain
single entries. Existing presets referencing the pack must continue to load (by ID / updated
CRC fallback) without ambiguity.

## Impact

1. **Storage waste:** each bundled-pack update permanently consumes additional shared pool
   space until manually deleted.
2. **Duplicate identities:** multiple pool entries share the same pack ID and display name,
   with no visible distinction in the app's flow except version/CRC in storage tools.
3. **Preset load failures:** presets saved with pack CRC `0` can fail with
   `RESONA_ERR_PACK_AMBIGUOUS`, showing `MISSING RPK` / missing-effect tiles. This was
   previously verified on device (2026-12-17) after a bundled-pack update left superseded
   entries in the pool.
4. **Manual recovery required:** users must inspect `storage view`, identify old entries with
   `used_by: []`, delete them, and reboot the app. The running app does not promptly rescan its
   catalogue after the pool changes; a reboot is needed for placeholders to resolve to the
   remaining entry.

Workarounds today:

- Plain `resona-lab app install .` installs the app only; it does not refresh bundled packs,
  so it avoids duplicates but cannot deliver pack updates.
- After a bundle update, delete the superseded entry (`used_by: []`) and reboot.
- `app clear-data` only erases the app's own storage; it does **not** clear the shared pack
  pool, so bundle scripts that call `clear-data` still leave duplicates.
- There is an explicit `resona-lab pack repair-preset-dependency` path for replacing an
  obsolete-target dependency (with CRC check and copy-on-write staging), but normal bundle /
  package installation does not perform equivalent replacement for routine pack updates.

## Likely Cause (client-side observation)

The shared pool appears to store packs as separate entries keyed by pack contents/CRC, and
normal package installation appends the incoming pack when its bytes/CRC differ from an
existing entry. Pack ID and version are not used to replace/upsert the existing entry, and
superseded unreferenced entries are not evicted automatically. Rebuilding with the same source
and version produces identical pack bytes/CRC and does not duplicate; changing the pack bytes
(including a version-only change) creates a new CRC and therefore a second entry.

## Requested Fix / Firmware Update

Please update the firmware / Resona Lab package installer so that installing an app package
with bundled algorithms behaves as an update rather than an append:

1. **Replace by pack identity (preferred):** when an incoming bundled algorithm has the same
   pack ID as an existing pool entry, validate the new pack (target, format, storage/memory
   checks), stage it copy-on-write, and replace the existing pool entry while keeping the pack
   ID and all preset records valid.
2. **Atomic cleanup fallback:** if in-place replacement is not possible, land the new pack
   first and then automatically retire/delete superseded entries with the same pack ID that
   are no longer referenced (`used_by: []`), or present a clear one-step “replace/clean up old
   version” action in Resona Lab.
3. **Preset compatibility:** ensure presets referencing the old pack CRC (including saved
   CRC `0` records) resolve to the single remaining pack entry without
   `PACK_AMBIGUOUS`/missing tiles; preserve stored parameters as the current CRC-fallback
   path does.
4. **Refresh the running app:** after pool changes, notify/refresh the app catalogue or
   reboot automatically so deleted/updated packs are reflected immediately.
5. **Optional visibility:** show all pool entries for a pack ID with version/CRC/`used_by` and
   provide a supported update/cleanup command so users do not need manual storage edits.

## Acceptance Criteria

- Updating a bundle with one changed bundled pack leaves exactly **one** pool entry for that
  pack ID, with the new version/CRC.
- Pool free space reflects replacement rather than accumulating old pack versions.
- Presets using the updated pack load correctly after the update (including CRC-0 preset
  records), with no `RESONA_ERR_PACK_AMBIGUOUS` and no manual storage deletion.
- Reinstalling an identical bundle is idempotent (no duplicate entries).
- `resona-lab app install .` app-only behavior remains unchanged, while the full
  package/bundle update path performs the pack replacement.
