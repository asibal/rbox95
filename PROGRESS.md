# Implementation progress — box3 chain app

Source plan: `IMPLEMENTATION-PLAN.md`. Update this file after each milestone so any agent can resume.

## Status

| Phase | State | Notes |
| --- | --- | --- |
| M0a — SDK 1.1.0 `entry_pack_id()` + host model/docs/tests | DONE (SDK side) | Tail field after `effects_status`, host model, docs, `tests/pack_identity`, `check_source` clean. Firmware impl is M0b (platform owner, pending). |
| M0c — install + sync SDK pin | DONE | Pin 1.1.0, sha256 `8af5b67d…` (see sync warning below). |
| M0 — rename `factory.c` -> `chain.c`, manifest, remove `program_ui.inc` | DONE | Done in "part 1"; manifest 0.2.0. |
| M1 — `chain_graph` model + C graph helper + default chain | DONE* | Preview-verified; device audio parity still to check. |
| M2 — UI bound to `g_fx`, param cache, editor, enable | DONE* | Preview-verified (editor, settings, EQ, enable paths). |
| M3 — `+` tile, ADD page, add-at-position | DONE* | Preview-verified to the pack-create step (unsupported in preview, by design). |
| M4 — pack enumeration/picker, remove/reorder | DONE* | Picker + fallback verified in preview; `entry_pack_id` path needs 1.1.0 firmware. Remove/reorder code-reviewed, device check pending. |
| M5 — app-store preset slots, SAVE button, boot restore | DONE* | Save verified in preview; reboot restore needs a box (preview storage is per-run). |
| M6 — model/variant, Encoder 2 mapping, bypass, faults | DONE* | Code-reviewed + editor paths preview-verified; device checks pending. |
| M7 — README/DEVELOPING/license polish | DONE | README rewritten for players; DEVELOPING rewritten (architecture, pin warning, limits). GPL headers already in sources. |

\* "DONE" = implemented and host/preview-verified where the desktop model allows. Nothing has
been installed on a box from this tree; the device matrix in plan §18 remains open (see
DEVELOPING.md "Still to verify on a box").

## Environment notes

- `resona-lab` is not on `PATH`. Use `/Applications/ResonaLab.app/Contents/MacOS/resona-lab`.
- Pinned SDK 1.1.0 cache: `/Users/asibal/Library/Caches/Resona Lab/sdks/1.1.0/8af5b67d…`
  (read-only; do not edit). SDK 1.0.0 cache also present.
- **SDK sync warning:** bare `resona-lab sdk sync .` downgrades this project to the published
  1.0.0 and rewrites `docs/resona/` guides (it did exactly that once during M0c cleanup; the
  pin was restored by hand). Until 1.1.0 is the published Lab SDK, do not sync. To re-pin after
  changing the SDK source: `sdk install <folder>`, write the new hash into `resona.sdk.lock`,
  confirm with `sdk status . --json`.
- The desktop `resona-app-preview` is a Rust model (lab-sim) shipped in the app bundle, not the
  SDK's C host. It does not expose `entry_pack_id`, so preview exercises the catalog fallback;
  pack creation is unsupported there (`PREVIEW: PACKS` toast, ADD disabled).
- Device build works: `/Applications/ResonaLab.app/Contents/MacOS/resona-lab app build .`
- A writable SDK source copy is at `/private/var/folders/hm/jmzlq2150fsbnl0y5j1_5jkh0000gn/T/opencode/resona-sdk-1.1.0`.

## Work log

- Read plan, project, renderer, factory controller, SDK platform/effects headers.
- Established baseline: `app build .` succeeds (factory app 0.1.0, 68 KB rpk).
- Started M0a.
- "part 1" (dd34714): M0 rename, rewritten `chain.c`, `chain_graph.*`, `chain_store.*`,
  renderer changes (SAVE header, `+` tile, ADD view), SDK 1.1.0 installed and pinned.
- Audit pass: build clean; preview verified main page (5 default pedals, SAVE, dirty dot),
  ADD page (EFFECT/POSITION END/ADD/REMOVE/SAVE PRESET), picker (velvet comb via fallback),
  Gate editor, AMP editor (AUTO model), settings, preview add refusal, and SAVE → "PATCH 1".
  Confirmed no `program_*` references in `src/`.
- Fixes from audit: `cg_recreate` now takes the bypass flag (model/variant changes no longer
  silently un-bypass); failed-add rollback destroys the instance only after a graph without it
  is committed; missing placeholders keep their stored factory/pack identity (a failed factory
  engine no longer becomes a removable "MISSING RPK"); `restore_missing_packs` can also revive
  factory placeholders; `chain_store` propagates platform write codes (so `STORAGE FULL` can
  trigger); stale `renderer.h` comments corrected.
- SDK host: `entry_pack_id` no longer writes the output buffer on a too-small `cap` (matches
  the `pack_identity` test's "untouched" check); cleaned generated artifacts out of
  `tests/pack_identity/`; `tools/check_source.py` passes (716 files). Reinstalled SDK
  (hash `f3822aed…` → `8af5b67d…`) and re-pinned this project; recovered from one bare
  `sdk sync .` downgrade to 1.0.0 (pin + guides restored; see warning above).
- M7 docs: README.md rewritten for players (How to use it, Controls, Changes 0.2.0);
  DEVELOPING.md rewritten (architecture, pin/sync warning, store schema, v1 limits, device
  verification list). No cover image yet (`images/cover.png` optional).
- Device bring-up (user-installed box3 on firmware 1.05): ADD always failed with
  "FIRMWARE NEEDED" — firmware has no `entry_pack_id()` (platform size 284, has=0) and lists
  packs by display name only (Digital Delay, Spring Reverb, comp1, tremolo1). Resolved by a
  verified catalog fallback using the pack project IDs from the workspace
  (`org.example.delay/spring/comp1/tremolo1/effect1`), committed as `39a45e9`. Serial-port
  diagnostics confirmed entry kinds/ids on device; probe code removed before commit.
- Model selector fixes: `cg_refresh` syncs the cached model from `effect_info.model`
  (AUTO creates resolved to model 0 by firmware but stayed AUTO in cache, so the editor showed
  "AUTO" with no counter and the first turn was a no-op); `cg_recreate` falls back to
  destroy-first when create-first fails with NO_MEMORY/BUDGET/FULL (large-model instances).
  Installed; awaiting user's on-device selector check (telemetry verifies model indices).
- ADD page: **RELOAD EFFECTS** (destroy + recreate all instances preserving order/settings,
  recovery from CPU-guard tripped effects) and **RESTART DEVICE** (`P->reboot()`, two-click
  confirm) rows; page now pages 5-at-a-time like Settings (7 rows). Preview-verified
  (reload toast + recreated chain; restart confirm + reboot request).
- Removal UX change: ADD page's REMOVE EFFECT row deleted (6 rows now); removal moved to the
  main page — long-press a pedal to enter move mode, long-press again to remove it (added packs
  only; factory effects refuse with a toast and stay in move mode). Hint is now
  "TURN MOVE PUSH DONE HOLD REMOVE". Preview-verified for the refusal path; pack-removal path
  reuses the existing transactional `remove_effect_at`.
- reverb2 support: catalog entry `{"reverb2", "org.example.reverb2"}` (verified against the
  device pool listing, file 98 "reverb2"); version bumped to 0.2.5 per the updated AGENTS.md
  rule (patch bump on every change; BOX VERSION row already displays `RESONA_APP_VERSION`).
- Preset slots fix (0.2.6): browse could only load populated slots, so empty slots could never
  become the active/save target and only slot 1 was editable. Clicking an empty slot in browse
  now activates it keeping the current chain (`activate_empty_slot`, persisted active slot).
  Enc2 preset-step still only loads populated slots (no silent retarget while playing).
- ADD/Settings shuffle (0.2.7): RELOAD EFFECTS + RESTART DEVICE moved from the ADD page to
  Settings (after USB OUT, before FIRMWARE/BOX VERSION); ADD page's SAVE PRESET row removed
  (header SAVE + double-click remain). Restart confirm var renamed `g_restart_confirm`, cleared
  on settings navigation/home. ADD page back to 3 rows.
- Web editor (0.2.8): the LIVTRA Resona Box Web Editor cannot drive box3 — it speaks the
  reserved platform management protocol (`F0 7D 4E 43`) over the 50-slot platform preset bank,
  which is suspended while the app owns the graph, and reserved frames never reach the app.
  Implemented box3's own SysEx protocol instead (`F0 7D 42 33`, `wx_handle` in `src/chain.c`):
  hello, chain headers, paged parameters/models/packs, set parameter/enabled/model/variant,
  add/remove/move, preset load/save (with the overwrite-confirm status), bypass, settings and
  Global EQ — all reusing the UI paths. `editor/index.html` is a single-page Web MIDI editor
  (every parameter on one page, plus presets/settings/EQ) with a `?demo=1` simulated box.
  Verified: device build clean; node loopback test of Client↔FakeBox (all commands, paging,
  clamping/snapping, save-confirm flow); in-browser demo smoke test (render, slider write,
  preset save, no console errors). Not yet verified on a box over USB MIDI (preview simulates
  no MIDI); added to the device checklist in DEVELOPING.md.
- JClones packs (0.2.10): catalog entries for DaTube/DuTape/LMC1/RS124/TapeHead/TubeDriver
  (`org.example.jclones-*`, verified in device pool listing); web editor demo list updated
  (`FAKE_PACKS` + reverb2). Real web-editor pack list is dynamic via WX `GET_PACKS`, so the
  catalog fix surfaces there automatically.
- Firmware feature request written: `FEATURE-REQUEST-entry-pack-id.md` (exact tail-field
  contract, ABI rules, acceptance tests) for the user to send to the firmware team (0.2.11,
  docs-only). M0b remains the external blocker for catalog-free pack detection.
- ADD page POSITION row removed (0.2.12): on-box adds append at the end; `add_effect_now(pos)`
  takes an explicit position so the web editor (WX `ADD_PACK`) keeps its position choice.
  Dead edit-mode state (`g_add_editing`/`g_add_position`/`edit_add_value`) deleted.
- Web editor position choice removed (0.2.13): Add-effect always appends at the end; WX
  `ADD_PACK` still carries a position (now always chain length) for protocol compatibility.
- Empty default chain + max 9 (0.2.14): `CG_MAX_FX` 8 → 9 (`BOX_UI_MAX_EFFECTS` 10); boot with
  no stored preset now starts with an empty chain (`cg_default_chain` deleted). The ADD
  catalog (`g_packs`, now 5 factory entries + up to 32 packs, `PACK_MAX` 37) heads the picker
  with Gate/Comp/Resona/NAM/Cab; a factory engine already in the chain shows state
  `PACK_PRESENT` ("IN CHAIN") and cannot be added twice. Factory effects are removable like
  packs (any slot removable). Web editor catalog mirrors this (FakeBox starts empty, `ADD_PACK`
  indexes 0–4 are factory; demo preset 0 keeps a factory-five snapshot). Preset store: slot
  stride 860 → 964 B still fits 4 slots in 4 KiB; `cs_init` migrates legacy 8-effect slots
  (highest first) so stored presets survive. Verified: device build clean; preview (empty
  main page, picker shows 5 factory entries, Gate add → pedal, reopened picker shows IN CHAIN);
  node protocol test vs FakeBox (empty start, factory add/dedupe/remove, cap 9); host test
  compiling real `chain_store.c` against SDK 1.1.0 headers (legacy fixture migration, 9-effect
  round-trip). Installed on the connected box as part of 0.2.15 below.
- Repo rules (0.2.15, docs-only): AGENTS.md now auto-installs the latest build whenever a box
  is connected (check `app info` after every successful build, install without asking; clearing
  device data still needs an ask). DEVELOPING.md updated to match. Box was connected (running
  0.2.13), so 0.2.15 was built and installed; `app info` confirms it running.
- Chain max reverted 9 → 8 (0.2.25): `CG_MAX_FX`/`BOX_UI_MAX_EFFECTS` back to the original
  values; empty start + factory-from-ADD retained. All preset-format migration code removed
  from `chain_store.c` (slot stride back to the original 860 B). Measured device builds —
  9 + migration (0.2.24): rpk 78,836 B / image 78,416 B / BSS 11,968 B vs 8 (0.2.25):
  78,500 / 78,080 / 9,920 (Δimage −336 B of migration code; ΔBSS −2,048 B: migration statics
  1,824 B + one `fx_t` 204 B + renderer/route arrays). Store footprint 3,920 → 3,504 B.
  Preview empty main page OK; auto-installed on the connected box (was 0.2.24), `app info`
  confirms 0.2.25. Web editor still caps at 9 (`editor/` untouched per AGENTS.md) — mismatch
  flagged.
- eq1 support completed (0.2.26 WIP): built + checked the eq1 sibling project (passes),
  imported its pack to the device pool, and corrected the catalog mapping to
  `eq1 → org.example.eq1`. (`effect_template` support removed afterwards at user request —
  pack uninstalled from the device.) Web editor left untouched per AGENTS.md; its live pack
  list is dynamic, only the demo list lacks eq1.
- Gain support (0.2.27): verified the gain1 sibling project (builds, 22 checks pass, already
  installed on the device as "Gain"); added catalog entry `gain → org.example.gain1`.
  Web editor untouched per AGENTS.md (live list is dynamic; demo list lacks Gain).
- delay2 support (0.2.28): verified the delay2 sibling project (builds, 26 checks pass,
  already installed on the device); added catalog entry `delay2 → org.example.delay2`.
  Web editor untouched per AGENTS.md (live list is dynamic; demo list lacks delay2).
- Firmware team replied to the feature request asking for the listing/add snippet;
  `EMAIL-SNIPPET-entry-pack-id.md` prepared (trimmed real code: catalog refresh with the
  feature-detect branch, fallback catalog, `cg_create_pack` source.id) for the user to email
  to support@livtraaudio.com (0.2.29, docs-only).
- Reverb series support (0.2.30): verified all nine `reverb_*` sibling projects (build +
  checks pass, already installed on the device); added catalog entries
  `reverb_* → org.example.reverb-*`. Web editor untouched per AGENTS.md (live list dynamic;
  demo list lacks them).
- Preset store format v2 (0.2.31, fresh start — resets slots/settings): settings at explicit
  offsets in a 128 B region; 12-entry directory at offset 128 (written last as commit point);
  variable-length slot records (per-effect `rec_len`, pack ID only for packs,
  `u16 params[param_count]`), explicit LE serialization, per-slot + directory CRCs.
  Append allocation with own-extent reuse and compact-on-full. `BOX_PRESET_COUNT` 12.
  Enc2 mapping stays index-based (identity mapping deferred; reserved bytes allow it later).
- User catalog IDs (0.2.33): up to 20 web-entered name→ID pairs persisted as directory entry
  12 in the shared payload pool (12-entry stores expand to 13 via compaction on first save;
  presets preserved). WX `GET/ADD/DEL_USER_CATALOG` (0x14–0x16); `fallback_pack_id` checks
  user entries before the compiled catalog; add/del refreshes packs + revives missing chain
  packs. Minimal standalone page in `web/index.html` (basic controls, demo mode) for GitHub
  Pages hosting; existing `editor/` untouched. Host store tests pass (40 checks).
- web/ page HELLO fix (0.2.34): device HELLO reply starts with u32 protocol=1 (as the full
  editor reads it); the minimal client skipped it, so appId parsed empty ("This is not box3
  (got )"). Client + demo fake now read/write the u32 first.
- Packaging documented (0.2.35, docs-only): `DEVELOPING.md` gains “Packaging the app +
  effect packs” — `app bundle` with compiled `.rpk` inputs (app last, one `--algorithm`
  per pack; standalone sibling packs verified incl. multi-pack), Lab container output,
  Creator Lab Community upload; runtime resolution still via installed pool.
- Web Manager naming (0.2.36): `web/index.html` retitled from “box3 effect IDs” to
  “Web Manager”; repo `AGENTS.md` now defines that term for the `web/` page.
- Web Manager backup/restore (0.2.37): WX `GET/SET_STORE_PAGE` (0x17/0x18, 160 B hex-paged
  raw app_store) + `RELOAD_STORE` (0x19, re-init store layer + settings/catalog resync,
  bypass-aware rebuild). Web Manager gains Backup-to-file (JSON) and Import (confirm,
  paged write, reload, refresh); demo fake implements the same commands. Lab's own preset
  backup verified to exclude app_store (50 platform presets + pack files only).
- Web Manager backup truncation fix (0.2.38): minimal client lacked the full editor's
  partial-frame reassembly, so split SysEx replies (~340 B store pages) parsed truncated;
  mirrored `handleMessage` partial handling and reduced `STORE_PAGE` 160 → 64.
- ITG STROBO TUNER support (0.2.66): catalog entry `itg strobo tuner →
  org.itg.strobo-tuner-dsp`; pack already installed on the device (pool 98), no
  workspace source found to verify. Web editor untouched per AGENTS.md.
- Auto-discard instead of auto-save (0.2.78): scene switches (S-box, Enc2 SCENE, MIDI
  CC22–24, WX `1A`/`1B`) no longer silently save a dirty preset first — unsaved live
  tweaks are discarded and nothing is written (SCENES-SPEC §3.4 reversed; scene-table
  changes stay dirty in RAM until SAVE). Reboot-solo entry no longer writes the chain
  snapshot to the app store; returning reloads the stored preset (legacy snapshot flag
  cleared once at boot, never applied). Store format unchanged (snapshot entry/API
  retained in chain_store, now unused by chain.c).
- Global EQ dot fix (1.0.1): settings renderer drew the GLOBAL EQ dot whenever the label
  matched, regardless of `global_eq_enabled`. Now gated on the enabled flag. Web editor has
  no such dot (Enabled checkbox), so no editor change was needed.
- Remaining, in order: M0b firmware `entry_pack_id()` (platform owner); device verification of
  the §18 matrix (auto-install when connected per AGENTS.md); optional follow-ups — confirm-on-dirty-load,
  missing-pack parameter restore, Enc2 mapping by identity instead of index.
