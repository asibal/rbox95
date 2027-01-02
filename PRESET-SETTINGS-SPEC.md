# Preset Settings — Specification

Status: **implemented in 0.2.160; typed TLV storage in 0.2.163**.

Applies to: preset record format v3 (`src/chain_store.c` / `src/chain_store.h`),
web-editor protocol handling (`src/chain.c`) and the web editor
(`editor/index.html`, including its `?demo=1` fake).

## 1. Purpose

Preset Settings are optional, per-preset-slot settings edited **only in the
web editor**. They are stored as a compact typed TLV payload in the `PST1`
section of the v3 preset record. The box validates the generic TLV structure
and interprets only the keys it recognizes (`SCENE_FADE_SPEED`, `PARALLEL`,
`PARALLEL_MIX`); unknown key
IDs are preserved in the payload but ignored when the preset loads.

Old text-format `PST1` version-1 sections are **not** read or migrated: they
are skipped as an unknown section on load, and saving that slot overwrites
them with the new format. With no settings the `PST1` section is omitted.

## 2. Stored structure

### 2.1 `PST1` section (version 2)

Section type `PST1` (`0x31545350U`), **version 2**, standard 8-byte v3 section
header:

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | Section type `PST1` |
| 4 | 2 | `payload_len` (TLV bytes that follow) |
| 6 | 1 | Section version = `2` |
| 7 | 1 | Section flags = `0` |
| 8 | `payload_len` | TLV entries |

Payload: zero or more entries back-to-back, no count field (payload length
bounds them):

```text
u8 key_id         // 1..127, non-zero, unique within the payload
u8 value_len      // 1..127 bytes
u8 value[value_len]
```

Generic validation (`cs_preset_settings_valid`):

- Empty payload is valid (no settings; serializer omits the section).
- Total payload <= **192 bytes**.
- Every byte in the payload (key ID, length, values) is **7-bit safe**
  (`< 0x80`) so the same bytes travel raw in the WX SysEx protocol.
- `key_id` non-zero, `< 128`, unique; `value_len` 1..127; each entry fits
  exactly; no trailing partial entry.
- `SCENE_FADE_SPEED` (`key_id = 1`) must have `value_len = 2` (its value is two
  7-bit groups: `ms = value[0] | (value[1] << 7)`, little-endian; valid range
  0 or 90–3000 ms; values below 90 are treated as 0/disabled, and values above
  3000 are ignored by the device).
- `PARALLEL` (`key_id = 2`) and `PARALLEL_MIX` (`key_id = 3`) must have `value_len = 1`
  (one 7-bit-safe byte).
- Unknown `key_id`s are structurally accepted and preserved verbatim; the
  device ignores them when interpreting behavior.
- Malformed `PST1` is ignored on load (base preset loads with no settings;
  scenes unaffected). A duplicate `PST1` v2 section or a nonzero reserved flags
  byte is treated as malformed settings and ignored too, rather than rejecting
  the whole record.

### 2.2 Size and examples

`SCENE_FADE_SPEED = 250`:

```text
section header: 8 bytes
payload:        01 02 7A 01        (key 1, len 2, 250 = 0x7A + 1<<7)
total section: 12 bytes
```

`SCENE_FADE_SPEED = 3000`:

```text
payload:        01 02 38 17        (key 1, len 2, 3000 = 0x38 + 23<<7)
```

An empty payload means no settings and no `PST1` section is stored at all.
Records with no settings remain byte-for-byte identical to a plain v3 record.

### 2.3 `cs_slot_t` and lifecycle

- `cs_slot_t` carries `uint8_t settings[192]` + `uint8_t settings_len`.
- `serialize_slot()` emits `PST1` v2 from that buffer; `parse_slot()` fills it.
  Every save path (SAVE, Save-As, rename, scene edit) preserves it.
- Settings are per preset **slot**, independent of scenes. Scene switching
  never modifies them. Editing settings saves immediately through
  `SET_PRESET_SETTINGS` without marking the live preset dirty.
- SAVE preserves settings; Save-As copies them; rename preserves them;
  clear/empty slot clears them.
- Preset JSON export/import is a human-readable key/value object derived from
  the TLV; see §5.

## 3. Recognized key IDs

### 3.1 `SCENE_FADE_SPEED` — key ID 1

- Value encoding: two 7-bit-safe bytes, `ms = value[0] | (value[1] << 7)`
  (0 or 90–3000 ms; whole milliseconds; values 1–89 are treated as 0).
- Web-editor label:
  - Name: **Scene Fade Speed**
  - Description: “Scene Fade Speed: when scene is changed, this fades the
    changed scene parameters. Enter value in ms (0 or 90-3000).”
  - Validation (web only): 0 or a whole number 90–3000.
- Device behavior: when `SCENE_FADE_SPEED` is present with a valid non-zero value
  and optional scenes exist, switching scenes interpolates **all changed
  parameters simultaneously** over the given duration (time-based linear
  interpolation in Q space, updated each app frame). Enabled on/off flags
  apply immediately with one graph rebuild. The fade starts from current live
  values; switching mid-fade retargets from the intermediate values (from the
  Box UI, MIDI or the web editor). Changing `SCENE_FADE_SPEED` while a fade is
  running retimes it from the current progress; changing it to 0 finishes the
  fade at its target. Manual param edits or SAVE finish the fade at its target
  first.
- Zero, absent, invalid or a value below 90 ms (treated as 0) keeps the
  existing instant scene switching behavior.

### 3.2 `PARALLEL` — key ID 2

- Value encoding: one 7-bit-safe byte, block number 1–7 (counts all blocks,
  including disabled ones; 8 is invalid because block 8 has no next block).
- Web-editor label: **Parallel**, value validation whole number 1–7.
- Device behavior: when present with a valid block number `p`, blocks `p` and
  `p + 1` run in parallel from the signal preceding block `p`; their outputs
  mix (gains from `PARALLEL_MIX`) into the next enabled block after them, or
  into the chain output if there is none. Both blocks must exist and be
  enabled (and have live instances); otherwise the normal serial chain is
  built.

### 3.3 `PARALLEL_MIX` — key ID 3

- Value encoding: one 7-bit-safe byte, percentage 1–100.
- Web-editor label: **Parallel Mix**, value validation whole number 1–100,
  optional (default 50).
- Device behavior: percentage of the mix sent to the earlier (`PARALLEL`)
  branch; the later branch receives `100 - value`. Absent or invalid values use
  50 (equal mix).

### 3.4 Applying parallel routing

- The preset's settings are parsed when a preset loads and the parallel routing
  is part of the graph built by that load (and any later graph rebuild while
  the preset is active, using the loaded block number). Saving settings for the
  active preset in the web editor also updates them and rebuilds the live graph
  immediately. Preset settings are per slot and independent of scenes. When a
  valid `PARALLEL` pair is active (both blocks enabled with live instances and
  not bypassed), the Box main page draws a white line in the upper part of both
  effect rectangles, and the web editor labels both effects **PARALLEL** instead
  of **FACTORY**/**RPK**.

## 4. Web-editor protocol (WX SysEx)

- `WX_CMD_GET_PRESET_SETTINGS` (`0x22`):
  - Request: `slot` u32, `start` u32 (byte offset), `count` u32.
  - Reply: `slot` u8, `total` u32 (payload bytes), `max` u32 (`192`), `start`
    u32, `count` u8, then raw TLV payload bytes (all 7-bit safe).
  - Empty/unused slot returns `total = 0`. Active slot returns the RAM mirror
    (immediately reflecting settings just set).
- `WX_CMD_SET_PRESET_SETTINGS` (`0x23`):
  - Request: `slot` u32, `len` u32, then `len` raw TLV bytes (7-bit safe,
    exact remaining request length, `len <= 192`).
  - Reply: `slot` u8. Status `ARG` malformed/over-length/truncated, `FULL`
    over cap, `FAILED` unused slot or store busy.
  - `len = 0` clears the `PST1` section entirely.
- The editor pages GET in 96-byte chunks; bytes are validated with the same
  TLV rules mirrored in JavaScript.

## 5. Web editor UI and export

- **Preset Settings** section appears after **Add an effect**.
- Shows the active preset's settings as a list with **Edit** (prompt dialog)
  and **Delete** buttons; the display always uses the key's `label` when
  defined (e.g. **Scene Fade Speed**, not `SCENE_FADE_SPEED`), falling back to the
  raw key for unknown IDs.
- **Add Preset Setting** opens a form with **Name** dropdown (predefined keys:
  currently only **Scene Fade Speed**, stored as `SCENE_FADE_SPEED`), the selected
  key's web-only help message below it, **Value** input, Add/Cancel. Keys
  already configured cannot be added again.
- Key definitions (`id`, `label`, `description`, validation, encode/decode)
  live in the editor only; the box validates generic TLV structure and
  interprets known IDs.
- Unknown key IDs read from the box are preserved opaque on write (not shown
  in the list, since the editor has no label/decoder for them).
- Preset JSON export uses an object (`"settings": {"SCENE_FADE_SPEED": "250"}`);
  import requires that object, validates known keys, and encodes TLV. A
  preset file with no `settings` object imports as no settings, clearing any
  settings the overwritten slot had; import waits for queued preset writes and
  reports a settings failure as a partial import (the chain is already saved).
- `?demo=1` fake mirrors TLV validation, per-slot settings and unused-slot
  rejection; `sw.js` cache bumped when editor assets change.

## 6. Implementation checklist (completed)

- [x] `PST1` v2 typed TLV storage, parser/serializer, `cs_slot_t` bytes/len.
- [x] `SCENE_FADE_SPEED` key ID 1 decode + simultaneous scene fade behavior.
- [x] WX GET/SET binary TLV protocol commands.
- [x] Editor TLV encode/decode, labels, Add/Edit/Delete UI, object export/import,
      `?demo=1` fake.
- [x] 0.2.163 version bump, docs/manual/spec updates, `sw.js` cache v28.
