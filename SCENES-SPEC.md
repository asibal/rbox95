# Scenes — Specification

Status: implemented in 0.2.45; MIDI control (§3.10) implemented in 0.2.46;
web-editor scene controls over WX (§3.3/§3.6 paths) implemented in 0.2.76;
chain-lock toast wording (§3.5) updated in 0.2.60; lock widened to
“any scene exists” in 0.2.61; lock-toast wording, DELETE-row
visibility (§3.6), and dirty scene-switch block (§3.4) in 0.2.62;
ADD SCENE dirty refusal + immediate switch (§3.6) in 0.2.63;
dirty-block/toast replaced by silent auto-save on switch (§3.4) in
0.2.64; DELETE SCENE closes the Scenes screen (§3.6) in 0.2.65;
auto-save on switch replaced by auto-discard (§3.4) in 0.2.78;
S-only header label when no optional scene exists (§3.8) in 0.2.79.
Decision I confirmed by the requester; decisions A–H are implemented as
assumed below.
Applies to: rbox95 preset handling in `src/chain.c`, header rendering in
`src/renderer.c`, and storage in `src/chain_store.c` / `src/chain_store.h`.
Since 0.2.157 the preset record envelope is format v3 (`RCS2`): scene data
lives in the payload of an optional `RSN1` section (see `PRESET-FORMAT.md`);
all scene semantics and validation rules below are unchanged. The legacy
on-flash offsets in §4 describe the pre-0.2.157 `RSC1` section layout; the
current `RSN1` payload layout is in `PRESET-FORMAT.md`.

## 1. Purpose

A preset may carry up to **5 scenes (S1–S5)**. A scene is a variant of the
preset — “a preset within the preset”:

- The **chain of effects is identical** in every scene: same effects, same
  order, same models/variants/pack identities.
- Only **effect parameter values** and each effect’s **on/off state** may
  differ between scenes.
- **S1 is the preset itself.** It always exists and is the active scene when
  a preset is loaded.
- **S2–S5 are optional.** A scene exists only after the user creates it
  (see §3.6).
- Scenes must be switchable **non-sequentially and quickly** (the intended
  use includes switching from a MIDI controller mid-performance), so
  activation must not depend on the previously active scene (§3.3).
  Switch triggers in scope: S-box scrolling (§3.2), the assignable
  Encoder-2 **Scene** action (§3.9), and MIDI control (§3.10), which
  advances/selects scenes and steps or Program-Change-selects presets.

Out of scope for this specification: scene names (scenes are numbered
only). (A web-editor UI arrived later, in 0.2.76 — see §6.)

## 2. Terminology and logical model

| Term | Meaning |
|---|---|
| Base / S1 | The preset as stored today: ordered effect list (identity, model, variant), per-effect `enabled` and parameters, preset name, whole-chain bypass. |
| Scene S2–S5 | A present optional variant. Logically, **every present scene has a full absolute value set**: for each effect in the base chain, an `enabled` flag and a value for every parameter of that effect — exactly the values that must be live while the scene is active. |
| Present | The scene has been created (and, once the preset is saved, stored). S1 is always present. Absent scenes have no stored data and cannot be scrolled to. |
| Active scene | The scene whose values are currently live in the effect chain. |
| Displayed/target scene | While S-box browsing (§3.2), the scene the user has turned to but not yet confirmed. Display only; the active scene is unchanged. |
| Union set | Per effect, the set of parameters (plus possibly the enabled flag) whose value differs from S1 in at least one present scene (§3.3). |
| Q value | A parameter’s normalized `u16` value (0–65535), the representation already used for base preset storage. All scene comparisons and storage use Q values, never floats. |

Logical equivalence rule: a present scene is fully defined by its absolute
per-effect enabled flags + Q values. The on-flash delta encoding in §4 must
reconstruct exactly those values when expanded (§5).

## 3. Behavioural requirements

### 3.1 Default activation

- Loading a preset (boot, preset-browse confirm, Encoder-2 PRESET+/−
  action, web-editor load) MUST activate **S1**.
- Activating an empty slot (no stored preset) MUST activate S1, with no
  optional scenes, and the current live chain as the unsaved base.
- There is no “last used scene” persistence in this specification: every
  preset load starts at S1.

### 3.2 Manual scrolling in the S box

The S box MUST behave like the preset header:

1. Encoder 1 turn moves focus across header items in the order
   Preset → **S box** → Volume → Settings → SAVE → pedals…
2. With the S box focused, **click** enters S-browse mode (yellow, like
   preset browsing). In browse mode the S box shows the *target* scene.
3. **Turn** in browse mode steps the target through the **present scenes
   only** (S1 plus each present S2–S5), in ascending order, **wrapping**
   around (S5 → S1, S1 → S5). Absent scenes are skipped and can never be
   landed on (§3.8, decision 4).
4. **Click** in browse mode applies the target scene (§3.3/§3.4) and exits
   browse mode. The focus stays on the S box.
5. **Long-press / home** in browse mode cancels browsing: the target is
   discarded, the stored active scene is shown again, nothing is applied.
6. A further long-press on the focused S box (not browsing) opens the
   Scenes screen (§3.6). See open decision A.

Highlighting mirrors the preset box: unfocused = ink on the panel;
focused = cyan with dim background and left bar; browsing = yellow.

### 3.3 Fast switching — the union rule

**Requirement.** On flash, for each effect, let the union set be every
parameter whose Q value differs from S1 in at least one present scene,
plus the enabled flag if any present scene’s enabled differs from S1’s.
**Every present scene MUST store its absolute value for every union
parameter** (and enabled flag, if in the union) — including scenes where
that value equals S1. Parameters outside the union are stored only in the
base record, never per scene.

Example — one effect, params a/b/c; S1: a10 b20 c30; S2 changes only
a→15; S3 changes only b→25. Union = {a, b} (+enabled if any scene toggles):

| Scene | a stored | b stored | c |
|---|---|---|---|
| S1 (in base record) | 10 | 20 | 30 (base only) |
| S2 | 15 | 20 | — |
| S3 | 10 | 25 | — |

**Activation algorithm (observable behaviour).** Activating any scene
MUST produce exactly that scene’s logical values (§2) regardless of which
scene was active before (including S1), and MUST do so by blindly writing
the target scene’s stored union values — no difference computation, no
replay of the previous scene’s delta, no sequential delta chain.
Correctness invariant: the live chain can only ever differ from S1 inside
the union (entries outside the union are equal in every scene), so writing
the target’s union entries sets every parameter that could possibly be
wrong. One graph rebuild is required only if an enabled flag changes.

This “better encoding” (§4) is accepted because it produces **identical
observable behaviour** to literally storing `{index, value}` pairs per
scene, with smaller storage and faster loading: the union index list is
stored once per effect, and each scene stores dense values aligned to it.

The Encoder-2 Scene action (§3.9) and MIDI scene selection (§3.10)
MUST use this same activation path: immediate, any-to-any, no
browse/confirm step.

### 3.4 Switching scenes discards unsaved tweaks (no auto-save)

A user-initiated scene switch (S-box click-apply, Encoder-2 **SCENE**,
MIDI CC22–CC24) **discards unsaved live tweaks and writes nothing**:
the target scene is applied via §3.3 (full restore when the live
values diverge from the active scene), so parameters/enabled edits
made since the last SAVE are thrown away on switch. Persisting tweaks
into a scene is SAVE's job alone (§3.7) — press SAVE before switching
to keep them. This supersedes the 0.2.64 silent auto-save on switch
(and returns to a discard rule, now without any save flash write);
there is no “SAVE THE PRESET BEFORE SWITCHING SCENES” message.
Scene-table changes (creation/deletion) are not tweaks: they live in
RAM, stay dirty across switches, and are persisted by the next SAVE.
If the graph commit refuses the switch, it rolls back to the previous
scene with live tweaks unchanged (tweaks are only discarded once the
switch applies). Absent-scene and no-other-scene attempts stay silent
no-ops.

The switch inside ADD SCENE (§3.6) uses this same path, with the new
scene copied from the live values first: pending tweaks therefore
become the new scene's RAM content, but nothing is auto-saved —
creation stays dirty until SAVE. Scene deletion (§3.6: deleting the
active S2–S5 scene applies S1 directly, discarding that scene's live
tweaks) likewise writes nothing; the deletion itself marks the preset
dirty for the next SAVE. Loading a preset is unaffected and still
discards unsaved changes, as today.

Edits made while a scene is active otherwise behave as edits **to that
scene**: they mark the preset dirty (§3.7) and are written into that
scene’s stored values on SAVE. Once saved, activation uses the §3.3
blind-union path.

### 3.5 Chain lock while scenes exist

While **any optional scene exists** — an active S2–S5, or any present
scene (loaded from the slot or just created, even before SAVE and even
if no parameter was changed) while S1 is active — **the chain cannot
be changed**. The lock lifts as soon as the last optional scene is
deleted; scenes are never silently cleared by a chain edit
(decision B, superseded in 0.2.61):

| Prohibited while scenes exist | Notes |
|---|---|
| ADD tile | **Not shown** while S2–S5 is active. On S1 it is shown, but clicking it is refused (next row). |
| Add effect (picker/ADD screen) | Refused with the toast below; any other entry point MUST guard. |
| Long-press on a pedal | No move mode, no remove, and no fall-through to home/back — but shows the toast **“DELETE ALL SCENES TO EDIT THE CHAIN”** |
| Move/reorder, remove effect | Prohibited (long-press is the entry point); attempts show the same toast. |
| Change effect type, variant, model, pack identity | Prohibited in the editor and via external commands; the attempt MUST NOT modify the effect and shows the same toast. (Focus behaviour: open decision E. SOLO-editor exceptions unchanged.) |

Every refused structural edit while scenes exist (add, move, remove,
type/variant/model change — on the box or via external commands) shows
the toast **“DELETE ALL SCENES TO EDIT THE CHAIN”** and changes
nothing.

Still allowed while S2–S5 is active: parameter edits, effect on/off
toggles, S scrolling/switching, the Scenes screen, SAVE, preset
browse/load (which resets to the loaded preset’s S1), settings, and the
whole-chain bypass toggle (live performance state; not scene content —
see §7, decision F).

While **S1** is active **and no optional scenes exist**, the chain may
be edited structurally as today.

### 3.6 Scenes screen (create/delete)

- Entry: **long-press on the focused S box** opens a **Scenes** screen
  modelled on the Add Effect screen (settings-style rows, turn to move,
  click to activate, long-press/back to return to the main page).
  Opening it MUST NOT change the active scene. (Assumed available in any
  active scene — open decision A.)
- Row 1 — **ADD SCENE**: value shows the scene number that will be
  created, or `FULL`.
  - Activation **appends** a new scene at the end: its number is the
    highest present scene number + 1 (never a hole left by a deletion).
  - The new scene is a **copy of the current scene**: its logical values
    are the currently live effective parameter + enabled values at the
    moment of activation (duplicate-current semantics). (Assumed —
    open decision C.)
  - On creation the active scene **immediately switches to the new
    scene** and the Scenes screen closes (back to the main page). The
    switch uses the §3.4 path: live tweaks were copied into the new
    scene above, so they survive as its content, but nothing is
    auto-saved — the new scene (and any other pending changes) stays
    dirty in RAM until SAVE persists it.
  - If S5 is present the row is disabled (`FULL`); activation MUST NOT
    create a scene (and does not auto-save). See open decision D for
    holes below S5.
  - Feedback: a toast naming the new scene (exact text TBD in UI test).
- Row 2 — **DELETE SCENE**: value shows the **current** scene (`S2`…`S5`).
  - The row is **only shown while S2–S5 is active**; on S1 the Scenes
    screen has just the ADD SCENE row (and turning cannot select a
    second row). S1 can never be deleted.
  - Activation deletes the current scene’s stored/logical values and
    marks the preset dirty (persisted on SAVE).
  - Deleting the active scene (S2–S5) immediately makes **S1** the
    active scene (base values applied; this internal fallback is
    internal switch: no save, tweaks discarded per §3.4) and **closes the Scenes screen**
    (back to the main page).
  - Deleting a scene shrinks the union recomputed at next SAVE: a
    parameter that only the deleted scene had changed drops out.

### 3.7 Dirty, SAVE, Save-As, and preset-load semantics

- The preset dirty indicator (yellow dot) MUST cover unsaved scene
  changes: parameter/enabled edits in any scene, scene creation, and
  scene deletion.
- **SAVE while S1 active:** writes the base from the live chain; retained
  optional scenes are rewritten unchanged (their absolute values now sit
  on the new base).
- **SAVE while Sx active:** writes the base **unchanged** (structure and
  S1 values from the retained base snapshot, since the chain is locked),
  recomputes Sx’s logical values from the live chain, and rewrites the
  scene section (union recomputed across all present scenes). Other
  scenes’ logical values are unchanged.
- **SAVE/Save-As to another slot** copies the whole record — base **and**
  scenes — to the target slot, which becomes the active preset. The
  active scene after Save-As remains the scene that was active.
- The existing overwrite-confirmation flow (`SAVE?`) applies whenever a
  used slot is saved with unsaved changes, including scene-only changes.
- **Loading any preset** replaces all retained scene state with the
  loaded record’s scenes, activates its S1, and discards unsaved scene
  edits/additions/deletions. Cancelling preset browse leaves the active
  scene untouched.
- Every save path (box SAVE, Save-As, web-editor save) MUST preserve and
  rewrite the retained scenes; no path may silently drop the scene
  section. (Since 0.2.61 the §3.5 lock refuses structural edits while
  scenes exist, so no structural-invalidation exception is needed.)

### 3.8 Rendering of the S box

- Main value: `S1`…`S5` — the active scene normally, the target scene
  while browsing. Exception: with no optional scene present, the lone
  base scene reads just `S` (no digit).
- No dots: the label is drawn at the maximum size that fits `S1` in
  the S box (scale 3), vertically centred. (Scene-presence dots under
  the value were removed in 0.2.90; see decision G.)

### 3.9 Encoder-2 action: “Scene”

- Settings gains a new assignable gesture action labelled **SCENE**,
  offered in the existing **ENC2 PRESS** list (`Settings > ENC2 PRESS`);
  the same shared action list also offers it for ENC2 LONG. Defaults are
  unchanged (PRESET + / BYPASS) — the user opts in. The new action MUST
  be appended at the end of the action list (existing stored action
  indices remain valid for current users’ settings).
- Each activation **scrolls through the activated scenes**: it advances
  the active scene to the next present scene in ascending order
  (S1 → first present optional scene → … → last present scene → S1),
  skipping absent scenes (§3.2), and **applies it immediately** via the
  §3.3 activation path — no browse/confirm step; unsaved tweaks are
  discarded (§3.4). Repeated presses cycle through all
  present scenes, giving any-to-any switching by repeated presses.
- If only S1 is present, activation is a no-op (the active scene stays
  S1).
- The chain lock (§3.5) follows scene existence, not the result:
  landing on S2–S5 hides the ADD tile; the chain stays locked on S1
  too while any optional scene exists.
- Like the other Encoder-2 actions today, it fires on the main page;
  it does not switch scenes from the editor or settings pages.
- Browse-mode interaction (confirmed — decision I): pressing it
  while S-browse is active cancels browsing (target discarded) and
  advances from the **active** scene; pressing it while preset-browse
  or Save-As is pending cancels that pending mode without
  loading/saving and advances the current preset’s scene.
- Assigning SCENE is a global Settings choice, persisted exactly like
  the other gesture actions; it is not stored per preset or per scene
  (§7).

### 3.10 MIDI control: preset up/down, scene select, Program Change presets

Fixed mapping (not settings-configurable). **Any value triggers** a CC
action (CC24’s value is the selector). Reception follows
`Settings > MIDI CHANNEL`: 0 (OMNI) accepts every channel, otherwise
only the configured channel. All ports (USB, BLE, UART) are accepted.
Only standard 3-byte CC and 2-byte Program Change messages are acted
on; the web-editor SysEx protocol is unchanged.

| Message | Action |
|---|---|
| CC20, any value | Preset down — `step_preset(−1)` (clamped at the first slot; loads the slot, hence its S1; discards unsaved tweaks). |
| CC21, any value | Preset up — existing `step_preset(+1)` semantics, likewise. |
| CC22, any value | Previous present scene (scene down) — mirror of CC23, wrapping within the present-scene list (§3.2). |
| CC23, any value | Next present scene (scene up) — same as the Enc2 SCENE advance (§3.9, decision I): cancels pending browse modes, applies immediately. |
| CC24, value `v` | Select scene `v+1` (0=S1, 1=S2, …, 4=S5) immediately via §3.3. Values > 4 are ignored; an absent scene is ignored. Pending browse modes are cancelled first (decision I). |
| Program Change `v` | Load preset slot `v+1` directly (`v` 0–11 for slots 1–12) if that slot is used; an empty slot shows `EMPTY SLOT` and changes nothing. Loading resets to that preset’s S1 (§3.1) and discards unsaved tweaks. Values ≥ slot count are ignored. |

Scene/preset switches from MIDI use exactly the on-box activation
paths (§3.3/§3.7), including the §3.4 discard-on-switch rule for
scenes (preset loads likewise discard unsaved changes) and the §3.5
chain lock while scenes exist.

Settings also shows a read-only **BLE MIDI** row with the best peer
information the platform exposes (there is no peer-name/address API):
`NONE` until any message arrives on the BLE MIDI port this boot, then
`SEEN CH<n>` (last channel heard; `SEEN` for non-channel messages;
state persists for the boot — no disconnect signal is exposed).
Tracking is two scalars updated in O(1) per BLE-port message, with
redraws requested only while Settings is open; no sends, parsing or
logging are involved. (Identity-inquiry parsing/logging was tried in
0.2.48–0.2.49 and removed in 0.2.50: the test device does not reply,
and the platform exposes no other peer identity.)

## 4. On-flash format

The scene section is **appended inside the existing slot record** — after
the base per-effect records, before the trailing CRC32 — and only when at
least one optional scene is present. With no optional scenes the record
is byte-for-byte what format v2 writes today. The slot header (magic
`RCS1`, version 2, total-length field) is unchanged; the total length and
CRC simply cover the extra section. Directory and settings formats are
unchanged; there is no migration.

### 4.1 Scene section layout (all integers little-endian)

Header (10 bytes):

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | Magic `RSC1` |
| 4 | 2 | `section_len` — from offset 0 to the last scene byte, excluding the slot CRC |
| 6 | 1 | `version` = 1 |
| 7 | 1 | `present_mask` — bit0=S2, bit1=S3, bit2=S4, bit3=S5; bits 4–7 reserved, must be 0 |
| 8 | 1 | `union_fx_count` — number of union-table entries that follow |
| 9 | 1 | Reserved, must be 0 |

Union table — one entry per effect that has any union entries, in
ascending `fx_index` order, param indices strictly ascending:

| Size | Field |
|---|---|
| 1 | `fx_index` — position in the base chain |
| 1 | `flags` — bit0: enabled is in the union; bits 1–7 reserved, must be 0 |
| 1 | `n_params` |
| n | `param_index[]` (u8 each) |

Per present scene, in ascending scene-number order (mask order):

| Size | Field |
|---|---|
| 2 | `scene_len` — this field + scene_no + dense data |
| 1 | `scene_no` (2–5) |
| … | Dense values, in union-table order. Per union effect: `enabled` (u8, only if flags bit0; values 0/1) followed by `q[param]` (u16 each) in union index order. |

Size formula:
`section_len = 10 + Σ_unionfx (3 + n_fx) + Σ_present scenes (3 + Σ_unionfx ((enabled?1:0) + 2·n_fx))`.
Typical (2 union effects × 3 params, one with enabled, scenes S2+S3):
10 + 12 + 2×16 = **54 bytes**. Theoretical worst (8 effects × 16 params,
all enabled in union, 4 scenes): 10 + 152 + 4×267 = **1230 bytes** on top
of a base record of up to ~900 bytes — see limits in §4.3.

### 4.2 Validation on load

A stored section is accepted only if **all** hold: magic matches;
`section_len` fits exactly in the bytes before the slot CRC and equals
the consumed length (no trailing bytes); `version` = 1; reserved
mask/flags/header bits are 0; `present_mask` ≠ 0; union entries are
unique and ascending in `fx_index`, each `< base effect count`, each
index list strictly ascending with every index `< ` that effect’s base
`param_count`; scene records appear in mask order with matching
`scene_no`; each `scene_len` equals the dense size implied by the union
table; every enabled byte is 0 or 1. **Any violation: ignore the entire
scene section and load the base preset with no optional scenes** — a
damaged scene section MUST NOT prevent loading the preset.

### 4.3 Limits

- One slot record (base + scene section) MUST NOT exceed the existing
  **2048-byte record buffer**. A SAVE whose record would exceed it fails
  with the existing `STORAGE FULL` outcome and the previously stored
  preset remains untouched.
- All 12 preset records plus the user catalog share the 4 KiB app store
  as today; scene data competes for the same pool and compaction rules.
  No scene may be silently dropped to make room — if it does not fit,
  the save fails.
- RAM-side caps mirror today’s: at most 8 effects, 16 params per effect.

## 5. Runtime model (logical → live)

On preset load, the retained state MUST be expandable to:

- **Base snapshot:** per effect, S1 enabled + Q values (for reverting to
  S1 and for computing deltas), plus the base structure used when saving
  from a non-S1 scene.
- **Scene table:** for each present scene, full absolute enabled + Q
  values per effect, obtained by starting from the base snapshot and
  applying the dense union values (§4.1).
- **Union table:** as stored/recomputed (§4.1), used for fast activation.

Activation (§3.3) writes only union entries from the expanded table; an
implementation may equivalently keep and restore full-copies internally
provided the observable behaviour (including §3.4 discard-on-switch
semantics) is identical.

## 6. Compatibility

- **New app, old records:** no scene section ⇒ no optional scenes; S1
  behaviour exactly as today.
- **Old app, new records:** the existing parser already stops after the
  base effect records and validates length/CRC over the whole record, so
  old builds load the base preset and ignore scenes. **Warning:** if an
  old build then re-saves that preset, the scene section is lost. This
  is accepted for this format (same pattern as the user-catalog
  expansion reviewers accepted in format v2).
- **Web Manager backup/import** transports the raw store opaquely, so
  scenes are included automatically.
- **Web editor protocol:** phase 1 exposed no scene commands; its
  preset load/save MUST still preserve retained scenes per §3.7.
  Since 0.2.76 it exposes `SET_SCENE`/`ADD_SCENE`/`DELETE_SCENE`
  (WX `1A`/`1B`/`1C`) driving the same §3.3/§3.6 paths as the Box UI,
  and `GET_CHAIN` carries trailing active-scene + present-mask bytes
  that older editors ignore.

## 7. Exclusions (confirmed)

Scenes store **only** per-effect parameter Q values and per-effect
enabled flags (within the union rule). Scenes do **not** store: chain
structure/order/effect identity/model/variant/pack data, preset name,
whole-chain bypass, master volume, Global EQ, or Encoder-2 mapping.
The whole-chain bypass is live performance state: toggling it does not
change any scene, and whichever bypass state is live at SAVE is written
as the preset-level bypass. (Decision F asks to confirm this reading.)
Choosing **SCENE** as an Encoder-2 action (§3.9) is likewise global
Settings state, not scene or preset content.

## 8. Acceptance scenarios (for the implementation stage)

1. Preset with no scenes: loads as S1; S scroll visits only S1; ADD tile
   shown; long-press pedal works as today.
2. Create S2 (duplicate of S1) — ADD immediately switches to S2 on the
   main page — change one param + toggle one effect, SAVE, reload
   preset: S1 active; scroll to S2 applies exactly the changed param +
   toggle, nothing else.
3. Union example (§3.3 table): with S2/S3 as defined, switching
   S1→S3→S2→S1→S3 (non-sequential) always lands on the correct absolute
   values; stored S2 contains b at its S1 value and vice versa.
4. Unsaved tweak in S2, switch to S3: the tweak is discarded (no
   write), S3 applies; switching back to S2 shows S2's stored values,
   not the tweak. With SAVE pressed in S2 before switching, the
   tweak is stored in S2 and survives the switch and a reload.
5. In S2: ADD tile absent (and unreachable by turning), long-press pedal
   changes nothing but shows the “DELETE ALL SCENES TO EDIT THE CHAIN”
   toast, model/variant edits likewise refuse with that toast;
   param and on/off edits still work and mark dirty. Likewise on S1
   while any scene exists (saved, or just created and unsaved with no
   parameter changed): clicking + ADD and long-pressing a pedal refuse
   with that toast and change nothing; deleting the last scene lifts
   the lock immediately.
6. Scenes screen: ADD appends highest+1 copying the current scene
   (live tweaks included, in RAM only — dirty until SAVE), immediately
   switches to it and returns to the main page; ADD at S5
   present shows `FULL` and creates nothing; DELETE in S3 removes S3,
   leaves S1 active and returns to the main page; on S1 the Scenes
   screen shows only the ADD SCENE row.
7. Absent-scene skipping: with only S2 present, scrolling cycles
   S1→S2→S1; S3–S5 never display as targets.
8. SAVE in S2 after tweaking: reload shows new S2 value, S1 and other
   scenes unchanged; SAVE in S1 after a base param edit keeps S2’s
   absolute override for that param.
9. Oversized scene content: SAVE fails with storage-full and the
   previously stored preset (base + scenes) still loads intact.
10. A format-v2 record with no scene section loads with S1 only; a
    scene-bearing record loads its base correctly even if the scene
    section is semantically invalid (§4.2).
11. With ENC2 PRESS set to SCENE and scenes S1/S2/S4 present: each
    press (main page) applies the next present scene immediately —
    S1→S2→S4→S1 — with correct absolute values at every step;
    unsaved tweaks are discarded (§3.4), not saved
    and not refused. The chain stays locked whenever scenes exist,
    including back on S1. With only S1 present, pressing does nothing.
    Existing users’ saved
    Enc2 assignments still select the same actions as before (§3.9).
12. MIDI (§3.10): CC20/CC21 step presets down/up (clamped, empty slot rejected);
    CC22/CC23 cycle present scenes down/up in both directions with wrap;
    CC24 values 0–4 select S1–S5 directly (absent/>4 ignored); Program
    Change 0–11 loads the corresponding used slot (empty rejected with
    `EMPTY SLOT`). All with any value, filtered by MIDI CHANNEL
    (OMNI accepts all), on any port; loaded presets start at S1.

## 9. Open decisions and assumptions to confirm

A. **Scenes-screen entry:** assumed long-press on the focused S box opens
   it from **any** active scene (so DELETE can target S2–S5), although
   the request phrased it as “long-press on S1”. If entry must be S1-only,
   DELETE needs another way to choose its target scene.
B. **Structural edits while S1 active:** originally recommended —
   adding, removing, moving, or re-typing/model-changing an effect
   **clears S2–S5** (positional union keys would otherwise point at
   the wrong effects), with a toast if scenes were dropped; that was
   implemented first. **Superseded in 0.2.61:** structural edits are
   simply refused (with the §3.5 toast) while any optional scene
   exists — saved or unsaved, on any active scene — until the user
   deletes the scenes explicitly. Alternative (remap scenes by effect
   identity) remains unimplemented.
C. **ADD SCENE copy source:** assumed the **live** values (including
   unsaved tweaks in the current scene). Alternative: the current
   scene’s last-saved/stored values.
D. **Append with holes:** literal append-end means if S5 exists ADD is
   `FULL` even when an intermediate scene was deleted, and a deleted
   middle number can never be recreated. Confirm, or should ADD use the
   first absent number?
E. **Locked editor controls:** TYPE/MODEL/variant focus while S2–S5
   active — assumed focusable but turning does nothing and shows the
   “DELETE ALL SCENES TO EDIT THE CHAIN” toast (§3.5; wording decided
   in 0.2.60, updated in 0.2.62). Alternative: skip those rows in
   editor focus.
F. **Bypass scope:** assumed whole-chain bypass is never scene content
   and is not restored/changed by scene switches (§3.4 discards params
   + enabled tweaks only). Confirm.
G. **S-box dots (removed in 0.2.90):** were one dot per **present**
   scene (§3.8); the S label now uses the whole box at maximum size
   instead.
H. **Browse preview vs. apply-on-click:** assumed turning in S-browse
   only changes the displayed target and **click applies**, mirroring
   preset browse (§3.2). Alternative: each turn step applies audibly.
I. **Enc2 SCENE during browse modes (confirmed):** pressing it cancels
   S-browse / preset-browse / Save-As pending state (discarding the
   pending target, applying nothing from it) and advances the current
   preset’s active scene (§3.9). Alternative: ignore the press while
   any browse mode is pending.
