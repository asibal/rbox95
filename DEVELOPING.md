# Developing RBOX95

rbox95 is a Box App (`org.tonio.rbox95`) that owns the whole effect chain. It grew out of the
SDK's factory app (`apps/resona_factory`); the pixel renderer is reused nearly unchanged, the
controller was rewritten around an App-owned audio graph. Full design: `IMPLEMENTATION-PLAN.md`;
milestone status: `PROGRESS.md`.

## Layout

- `src/chain.c` — UI controller: pages (main, editor, settings, Global EQ, ADD EFFECT, RPK
  picker), input, Encoder 2 mapping, rendering glue, boot/`effects_begin`.
- `src/chain_graph.c` / `.h` — the chain model (`fx_t g_fx[8]`, in play order; the chain starts
  empty — there is no default chain), instance
  creation, the parameter cache (there is no `effect_param_get` for a handle, so `fx.values[]`
  is the source of truth, seeded from `effect_param_info().def`), and the small C graph helper
  over `effects_graph_set`. Bypass is an App route (`Guitar → Output`), not a platform setting.
- `src/chain_store.c` / `.h` — App-owned settings + preset slots in the 4 KiB `app_store`:
  128-byte settings region (`RCH3` v2), `RCD1` v2 slot directory (12 preset slots plus the
  catalog and extension entries) and variable-length payloads. Preset slot records use the
  v3 section envelope (`RCS2`, `PRESET-FORMAT.md`: `RFX1` effects + optional `RSN1` scenes);
  parameters are quantized to uint16 in `[min,max]`. Old `RCS1` records are ignored as
  blank slots and left untouched until that slot is saved. Flash writes are stepped:
  `cs_save_*` validate/serialize and queue, `cs_pump()` does one `app_store_write` per
  `TIMER_STORE` tick in `chain.c`. One device write takes ~100 ms and the event budget is
  200 ms, so writing payload+directory+settings synchronously in the SAVE event crashes the
  App ("event stopped: time limit") — never batch store writes in an event/frame again.
  Reboots after a save go through `reboot_when_store_idle()`.
- `src/renderer.c` / `.h` — pixel UI (320×172 RGB565), effect tiles are coloured
  rectangles with the effect name. Header has a fourth item, SAVE (`BOX_UI_MAIN_SAVE`);
  the last tile is the dashed `+` ADD tile (`BOX_UI_MAX_EFFECTS` 9 = 8 pedals + ADD).
- `editor/index.html` — the single-page web editor (plain HTML/JS, Web MIDI over USB or Web
  Bluetooth BLE-MIDI, `?demo=1` runs a simulated box in-page). It speaks the app-owned SysEx
  protocol below; edit the two sides together. Device Settings and Global EQ are currently not
  supported in the web editor (commands `11`–`13` remain in the firmware protocol but are unused
  by the editor UI) — those stay on the Box's Settings page. The editor is an installable
  PWA whose canonical URL is https://asibal.github.io/rbox95/editor/ (the manifest
  `id`/`start_url`/`scope` are absolute there); `editor/` carries its own
  `manifest.webmanifest`, `sw.js` and `icons/` (generated from `images/cover.png`) —
  bump the editor `CACHE` name in `editor/sw.js` when the cached shell changes. The
  legacy standalone `web/` page is no longer updated apart from automatically
  redirecting to the editor URL.
- `controller/` — Creator Lab companion interfaces for the same app SysEx protocol:
  `mobile/` is the phone touch controller and `shared/rbox95-protocol.js` is its protocol
  client (mirrors `editor/index.html`). Native Lab Control hosts provide raw MIDI/BLE framing;
  the controller still pages replies to the same BLE-safe sizes as the editor.

## Why App-owned presets

`effects_begin()` suspends platform presets for the App's lifetime, so `program_*` cannot load
or save this graph. There are deliberately no `program_*` references in `src/` except the
read-only `program_resources()` snapshot behind the Settings **FS/PS RAM** row and the CPU-max
check (the Settings snapshot is one call when Settings is opened, never polled; it reports the
live App-graph counters and touches no preset state). The generic
"don't copy presets into app_store" guidance does not apply here — this App *is* the preset
system. Transactions follow the plan: create-before-destroy for model/variant changes, commit
the new graph before destroying a removed instance, roll the array back on rebuild failure.

## Installed-pack enumeration and the SDK 1.1.0 pin

Listing installed RPKs by their reverse-DNS pack ID needs `resona_platform.entry_pack_id`, a
tail-extension added after `effects_status` in SDK 1.1.0 (`RESONA_PLATFORM_VERSION` stays 1).
`cg_has_entry_pack_id()` checks `P->size` before touching the tail pointer; on older firmware
the App falls back to a compiled catalog of the supported workspace and community pack IDs (Micro Gain
`org.tonio.rbox95.fx.gain`, Micro EQ `org.tonio.rbox95.fx.eq`, Micro Delay
`org.tonio.rbox95.fx.delay`, Micro Reverb `org.tonio.rbox95.fx.reverb`, Micro Room
`org.tonio.rbox95.fx.room`, Micro Chorus
`org.tonio.rbox95.fx.chorus`, Micro Flanger `org.tonio.rbox95.fx.flanger` and Micro
Tremolo `org.tonio.rbox95.fx.tremolo`, from the App-owned `algorithms/micro-*` projects)
matched by entry name, and marks anything else `ID ?`. The standalone SDK example
`sdk_*` block packs are not in the compiled catalog: they resolve only through
`entry_pack_id()` on newer firmware or a user-saved catalog entry.

The 1.1.0 SDK is installed in the shared cache from a working copy
(`…/T/opencode/resona-sdk-1.1.0`, hash in `resona.sdk.lock`). **Do not run bare
`resona-lab sdk sync .`** while 1.1.0 is unpublished: sync moves the pin to Lab's published
SDK (1.0.0) and rewrites the guides, silently dropping the tail field the App compiles against.
After changing the SDK source: `sdk install <folder>`, then write the new `version`/`sha256`
into `resona.sdk.lock` yourself and confirm with `sdk status . --json`. The matching firmware
implementation (reading the stored pack metadata ID) is a platform-owner deliverable (plan
§14.5, milestone M0b) and is still pending; until it ships, devices use the fallback.

## Build / preview

```bash
resona-lab app build .      # device build → build/org-tonio-rbox95.rpk
resona-lab app preview . --out shot.png [--event selector:turn:9 --event selector:click ...]
```

Preview notes: the desktop model has no DSP, models or stored packs, and its platform may lack
`entry_pack_id` (fallback path). Pack creation returns unsupported there — the ADD page shows
`UNAVAILABLE`/`PREVIEW: PACKS` and stays usable. Preview storage is temporary per run, so
save/reboot restore can only be verified on a box.

## Packaging the app + effect packs (one install for users)

The eight Micro packs are App-owned algorithms nested in `algorithms/micro-gain`,
`algorithms/micro-eq`, `algorithms/micro-delay`, `algorithms/micro-reverb`,
`algorithms/micro-room`, `algorithms/micro-chorus`, `algorithms/micro-flanger` and
`algorithms/micro-tremolo`
(ids `org.tonio.rbox95.fx.gain` / `.eq` / `.delay` / `.reverb` / `.room` / `.chorus` /
`.flanger` / `.tremolo` — an owned algorithm's ID must start with the app's ID plus
`.fx.`). Lab discovers them (`resona-lab app algorithms .` lists all eight), so releasing from this
project —
Creator Lab GUI upload, or `resona-lab app prepare-install .` followed by
`resona-lab app install-plan <plan>` — ships the app and its packs as one Community
package. Plain `app install .` installs the app only; it does not refresh the bundled
packs on the box.

The manual equivalent (what `rbox95-bundle.sh` runs before its local install-checked
step) assembles the same bundle from the compiled pack `.rpk` files. Verified
2026-12-17 with the nested algorithms under SDK 1.1.0:

```bash
LAB="/Applications/ResonaLab.app/Contents/MacOS/resona-lab"
$LAB app build .                          # build/org-tonio-rbox95.rpk
$LAB pack build algorithms/micro-gain     # algorithms/micro-gain/build/org-tonio-rbox95-fx-gain.rpk
$LAB pack build algorithms/micro-eq       # .../org-tonio-rbox95-fx-eq.rpk
$LAB pack build algorithms/micro-delay    # .../org-tonio-rbox95-fx-delay.rpk
$LAB pack build algorithms/micro-reverb   # .../org-tonio-rbox95-fx-reverb.rpk
$LAB pack build algorithms/micro-room     # .../org-tonio-rbox95-fx-room.rpk
$LAB pack build algorithms/micro-chorus   # .../org-tonio-rbox95-fx-chorus.rpk
$LAB pack build algorithms/micro-flanger  # .../org-tonio-rbox95-fx-flanger.rpk
$LAB pack build algorithms/micro-tremolo  # .../org-tonio-rbox95-fx-tremolo.rpk
$LAB app bundle \
  --algorithm algorithms/micro-gain/build/org-tonio-rbox95-fx-gain.rpk \
  --algorithm algorithms/micro-eq/build/org-tonio-rbox95-fx-eq.rpk \
  --algorithm algorithms/micro-delay/build/org-tonio-rbox95-fx-delay.rpk \
  --algorithm algorithms/micro-reverb/build/org-tonio-rbox95-fx-reverb.rpk \
  --algorithm algorithms/micro-room/build/org-tonio-rbox95-fx-room.rpk \
  --algorithm algorithms/micro-chorus/build/org-tonio-rbox95-fx-chorus.rpk \
  --algorithm algorithms/micro-flanger/build/org-tonio-rbox95-fx-flanger.rpk \
  --algorithm algorithms/micro-tremolo/build/org-tonio-rbox95-fx-tremolo.rpk \
  --out rbox95-bundle.bin \
  build/org-tonio-rbox95.rpk
# Upload rbox95-bundle.bin via Creator Lab (Community upload).
```

Gotchas (all verified empirically):

- Arguments are **compiled `.rpk` files** (app last), not project directories —
  passing a directory fails with `Is a directory (os error 21)`.
- `--algorithm` is repeatable, one flag per pack.
- The output is a Lab bundle container, **not a zip**, whatever the filename.
- Bundling does not embed DSP in the app binary: installs deliver the packs into
  the device pool and the app still resolves them there at runtime by pack ID.
- The packs were renamed when they moved under `algorithms/`: the first four from the
  standalone IDs (`org.tonio.gain` / `.eq` / `.delay` / `.reverb` in the old sibling
  projects), Chorus/Flanger/Tremolo from the SDK example IDs (`org.example.sdk-chorus` /
  `.sdk-flanger` / `.sdk-tremolo`, display names `sdk_chorus` etc. → `Micro Chorus` etc.).
  Presets saved under the old IDs were migrated on the one device that ran them
  (load via a temporary alias in 0.2.118, then re-save); the alias code was removed in
  0.2.119 — preset records now reference the owned IDs directly.
- Bundled packs carry no custom UI (`ui_draw`/`on_event` null, `get_param` fed by a
  plain values mirror): the six template packs dropped `ui.cpp`/`ui.h` in 0.3.0
  (0.2.166 app) — device code fell ~10 KB → ~1–3 KB per pack — and Delay/Room were
  already UI-less at 0.2.0. Room's defaults were retuned in its 0.3.0 (1.0.3 app:
  Mix 18 %, Decay 1.5 s, Damping 80 %, Diffusion 35 %, Pre-Delay 3 ms). Inside RBOX95 the pack screen is only ever used by
  reboot-solo (`program_effect_screen_*`); UI-less packs show the app's
  "EFFECT HAS NO SCREEN" page there. Versions: percent params are `STEPPED 1.0`
  across the set, the Chorus/Flanger/Tremolo RATEs are `LOG` (DECAY already was), and
  Micro Delay's TIME default is 150 ms. The ext tables live in `params.h` (in
  `main.cpp` for Delay) — Flow-generated files, so rebaseline the six template packs
  with `flow <p> from-code --replace-flow` after editing them, before `app build`.
  Micro Delay is single-file hand-written C++: Flow reports "cannot sync:
  src/dsp.cpp is missing", which `app build` tolerates (only Flow-ahead mismatches
  gate); `pack build` regenerates its `flow.json`. Do not "fix" it by splitting files.
- Updating bundled packs on a box leaves the superseded entries in the device pool
  alongside the new ones. Preset records saved with CRC 0 then fail to instantiate
  (`PACK_AMBIGUOUS` → MISSING RPK tiles; verified on device 2026-12-17). After an
  update, delete the old unreferenced entries (`storage view` → `storage delete`
  with `used_by: []` and matching CRCs), then reboot the app — the running app did
  not rescan its catalog promptly after the pool change, but boot scan + active-slot
  load revives the placeholders with their stored parameters intact.
- Keep each `algorithms/*/resona.sdk.lock` at this project's 1.1.0 lock (write
  `version`/`sha256` by hand — never bare `sdk sync`, see above). Trust is per nested
  project: `resona-lab trust allow algorithms/<name> --acknowledge-native-code` once
  before `check`/`pack build`.
- `app build` Flow-syncs the owned algorithms and refuses hand-edited code. If one
  drifts (micro-reverb's and micro-chorus's Flows were already ahead of their code), rebaseline with
  `resona-lab flow algorithms/<name> from-code --replace-flow`: it rebuilds `flow.json`
  from the code and leaves `src/` untouched (verified by hash). Never "fix" drift with
  `flow sync --replace-code` — that regenerates the DSP from the Flow graph.
- On firmware without `entry_pack_id`, the shipped app build must already contain
  catalog entries (compiled `catalog[]` in `fallback_pack_id`) for the bundled
  packs — user-entered IDs are per-device and do not ship. Once the
  `entry_pack_id` firmware lands, catalog entries become unnecessary.

## Web editor protocol

The LIVTRA Resona Box Web Editor cannot drive RBOX95: it speaks the platform management channel
(`F0 7D 4E 43 70/71`, preset-program ops over the 50-slot platform bank and the five factory
blocks), which the firmware owns, and those presets are suspended while this app owns the audio
graph. Reserved frames never reach the app, so there is nothing to hook. RBOX95 therefore defines
its own SysEx (`wx_handle` in `src/chain.c`, mirrored by the `Client`/`FakeBox` in
`editor/index.html`):

- Request `F0 7D 42 33 CMD SEQ args… F7` (`CMD < 0x40`); reply `F0 7D 42 33 CMD|0x40 SEQ STATUS
  payload… F7`, `STATUS` 0 ok / 1 bad argument / 2 save needs confirm (resend with force=1) /
  3 failed / 4 out of memory / 5 CPU budget / 6 chain full (last three from `wx_status_for_rc` on
  the `0A`/`06`/`08` create paths, so the editor can show the specific refusal (short text in the
  top-bar status, detail under the Add dropdown); older editors degrade to the generic failure
  text). BLE MIDI transports/hosts (Lab Control on phones, Web Bluetooth) drop a single SysEx
  frame near 256 bytes, so every reply is kept within 240 bytes: the editor/controller page
  parameters (3/page), models (5), packs (6) and the saved-ID catalog (2), GET_CHAIN trims
  titles only when an 8-effect chain would exceed the budget, and store pages cap at 111 bytes.
  A graph commit is not CPU-benchmarked, so CPU overload surfaces
  later as a latched `fault` flag in `02` (the unit's time guard bypasses the effect). CPU-max
  determination lives entirely on the device: every successful add/remove (Box UI or web
  editor) captures the CPU before the change (adds) and records it again 1 s later
  (`TIMER_CPU`); an add whose settled CPU drops by more than 10 points versus its before
  value sets `cpu_max` (and toasts "CPU Maxed" on the Box) — adding an effect should raise
  CPU, never drop it. The editor shows "Effect Added" at once, then reads the recorded
  result back 1.5 s later and displays it without comparing anything itself.
- Integers are 7-bit-safe: `u8` is one raw byte (<128 by construction); `u32`/`i32`/`f32` are
  five 7-bit little-endian groups. Strings are a `u8` length + sanitized ASCII.
- Commands: `01` hello (protocol/app id/version), `02` chain headers + bypass/slot/dirty/volume,
  `03` effect parameter page (name/unit/min/max/def/step/flags/value per row), `04` set parameter
  (replies with the applied value), `05` set effect on/off, `06` set model by bank position
  (-1 = AUTO), `07` model page, `08` set Gate variant, `09` add-catalog page — the five factory
  engines first, then installed packs (state 0 = addable, 3 = factory engine already in chain),
  `0A` add catalog entry at position, `0B` remove effect (any effect, factory included), `0C`
  move effect, `0D` preset slots,
  `0E` load preset (an empty slot becomes active keeping the chain, like the Box UI), `0F` save
  preset (another slot becomes active first, unsaved-in-it, like `activate_empty_slot`), `10`
  bypass, `11` settings + Global EQ read, `12` set setting (volume/input gain/loopback/BT/USB
  volume/MIDI channel/USB-out split), `13` set Global EQ (persist 0 while dragging, 1 on release;
  `11`–`13` are not used by the web editor UI — Device Settings/Global EQ are Box-page only),
  `1A` switch scene (arg scene 1–5; discards unsaved tweaks, writes nothing), `1B` add scene (append-copy of
  the current scene, switches to it), `1C` delete the active scene (falls back to S1). `02`
  ends with two trailing bytes — active scene and present-scene mask (bit0=S2..bit3=S5) —
  absent on older builds, which the editor detects to disable its scene controls. Scene
  replies are (active scene, mask, requested/created/deleted aux byte), `1D` rename preset
  (args slot, name — 1-5 printable ASCII, the rename input cap; the slot record still reads
  names up to 15 chars, so older longer names load as before; stored slots only, the
  live chain and its dirty state untouched; the editor's Save As is `0F` with force), `1E`
  last recorded CPU (one `i32` percent, -1 = none recorded yet since preset load, plus one
  `u8` cpu_max flag; reads device state only and never polls the platform — the editor calls
  it once, 1.5 s after its add/remove, to report "Effect Added/Removed (CPU: X%)").
  Commands `14`–`19` are the Web Manager's catalog/store commands; `1F` get custom MIDI
  controls (paged `u32 start`, `u32 total`, rows `{u8 cc, mode, preset, u32 param_index,
  u8 kind, u8 engine, str effect_label, str param_name}`), `20` add (args `cc, mode, preset, chain idx,
  param idx`) and `21` delete (`u32 idx`). Custom MIDI controls are stored in the legacy
  snapshot extension directory entry (index 13) wrapped in `REX1` + feature magic `RCM1`;
  old firmware ignores the opaque entry, and `cs_save_settings()` prunes an extension whose
  feature magic is not registered by the running build. The editor Device Manager lists only
  effects in the current chain and uses Direct only for RPK params whose real range fits
  0–127; factory params are Normalized only. MIDI CC20–24 stay reserved, duplicates are
  allowed and applied first-match-wins. `param_index` `0xFF` is the Toggle Effect sentinel
  (CC value 0 = off, 1+ = on; allowed on all effect kinds, Direct allowed even on factory
  engines). Settings Enc2 actions include `CC 127` (appended to the action enum so stored
  indexes stay valid), which calls the custom MIDI apply path for CC 127 alternating
  values 127 and 0 on each trigger (starting with 127).
- The handler reuses the UI's own paths (`toggle_effect`, `cg_recreate`, `add_effect_now`,
  `load_slot`, `save_current_preset`, …) in `app_event`, so dirty flags, toasts and rebuild
  rollbacks behave exactly as on the Box. Preview does not simulate MIDI transport, so only the
  `?demo=1` fake exercises the page off-device; the real chain needs a box over USB MIDI.

## Known limits (v1)

- Device Settings and Global EQ are not supported in the web editor; use the Box's Settings page.
- `MAX_FX` 8 (the 5 factory engines, each at most once, plus RPK effects; the chain starts
  empty), `MAX_PARAMS` 16. A pack exposing more parameters shows and saves only the first 16.
- Encoder 2's effect mapping stores a chain *index*, remapped on insert/move/remove
  (`enc2_on_insert`/`_move`/`_remove` in `chain.c`) and cleared on preset load; the
  persisted index can still point at a different effect after a raw store import.
- A missing-pack placeholder retains its stored Q values (`fx_t.missing_q`); on revival
  they are reapplied like a preset load. A factory placeholder left by a failed
  create-after-destroy in `cg_recreate` keeps its float cache but not Q values.
- Double-click-to-save is disabled on the ADD EFFECT and picker pages (they have their own SAVE
  row); it works on main, editor, settings and Global EQ.
- Bypass is App-owned routing. Whether `RESONA_SETTING_BYPASS` also applies to App graphs is an
  open device question (plan §19.3); the App does not write that setting.
- The web editor is verified against its in-page fake (`?demo=1`) and the protocol loopback
  test, but not yet against a Box over USB MIDI — preview simulates no MIDI transport.
- `heap_bytes` is 0; routes use a static buffer, instances are platform-owned.

## Still to verify on a box

Installs are automatic when a box is connected (AGENTS.md, *The loop*). Device checklist (plan §18): factory-parity audio,
two real RPKs added at position 0/middle/end (needs 1.1.0 firmware for distinct IDs), remove and
reorder while playing, model/variant changes with changing parameter counts, save/reboot
restore, missing-pack restore after reinstall, USB/Bluetooth monitoring and capture routing,
bypass behaviour, block-size changes, CPU-overload fault markers, a long soak of edits and
rebuilds, and the web editor over USB (`editor/index.html` against the installed app: connect,
drag every parameter type, add/move/remove, save/load each slot). Install with
`resona-lab app install .`.
