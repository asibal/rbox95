# Preset Settings — Specification

Status: **implemented in 0.2.160**.

Applies to: preset record format v3 (`src/chain_store.c` / `src/chain_store.h`),
web-editor protocol handling (`src/chain.c`) and the web editor
(`editor/index.html`, including its `?demo=1` fake).

## 1. Purpose

Preset Settings are optional, extra key/value settings that belong to an
individual preset slot. They are edited **only in the web editor**; the device
UI does not show or edit them. The box stores one opaque `KEY: value` text
document per slot and validates its generic shape (size, printable ASCII, line
and key syntax, uniqueness), while each known key is interpreted by the box
only where a feature exists (`FADE_SPEED` today). Unknown keys are preserved
and ignored when the preset loads.

## 2. Data format

Canonical document: plain ASCII text, one entry per line separated by `\n`
(LF, no CRLF), no trailing newline and no empty lines:

```
FADE_SPEED: 250
```

- Split each line on the **first** `:`; canonical form is `KEY: value` (one
  space after the colon, at least one value character).
- Key: `[A-Z0-9_]{1,24}`; unique within the document. The web editor
  normalizes typed/pasted keys: lowercase `a–z` → `A–Z`, any other invalid
  character/symbol → `_`. The current Add form selects keys from a predefined
  dropdown, so they are already canonical.
- Value: printable ASCII `0x20–0x7E`; may contain commas, spaces and colons.
  Values are not interpreted by the box unless a known key says so.
- Key semantics are versioned in the key name itself (`FADE_SPEED2` would be a
  new key); the box does not enforce semantic versions.
- Maximum document size: **192 bytes** of text including line separators. The
  limit is reported by the box (`max`) and enforced by the editor and box.
- Over-cap or malformed requests are rejected (`FULL`/`ARG`), never truncated.
- Blank/whitespace-only text means no settings (see §2.1).

### 2.1 Blank / absent settings (optionality rule)

Preset Settings are **purely optional**:

- A blank document adds nothing to the saved preset: no `PST1` section is
  stored, and the slot record is byte-for-byte the same as a format v3 record
  without settings (`RFX1` + optional `RSN1` only — same length, same CRC32).
- Saving no settings never creates an empty section or rewrites other preset
  data just to record "no settings".
- Clearing all settings entries removes the `PST1` section (the record shrinks
  back to the lean form).
- Absence of the section means "no Preset Settings", identical to blank.

## 3. Storage in the v3 Greenfield record

Preset Settings are an optional **`PST1`** section in the slot record's v3
section table (`PRESET-FORMAT.md`), alongside `RFX1` FX and optional `RSN1`
scenes:

```
[RCS2 envelope + name] [RFX1 FX] [RSN1 scenes?] [PST1 settings?] [CRC32]
```

No directory, settings-region, catalog or extension format change is involved.

### 3.1 Section layout

Section type **`PST1`** (`0x31545350U`, bytes `50 53 54 31`), version **1**,
standard 8-byte v3 section header:

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | Section type `PST1` |
| 4 | 2 | `payload_len` = `2 + text_len` |
| 6 | 1 | Section version = `1` |
| 7 | 1 | Section flags = `0` |
| 8 | 2 | `text_len` (bytes of document text, 1–192 when present) |
| 10 | `text_len` | Document text (`KEY: value` lines joined by `\n`) |

The section is omitted entirely when blank. A non-blank section adds 10 bytes
of overhead (8-byte section header + 2-byte `text_len`) plus the document
bytes; with the maximum 192 bytes of text the section is 202 bytes.

### 3.2 Parsing, validation and preservation

- The v3 parser collects sections in any order by `payload_len`; `PST1` is
  independent of `RFX1`/`RSN1`. At most one `PST1` v1 section is allowed;
  duplicate `PST1` makes the record invalid.
- `payload_len == 2 + text_len`, `text_len <= 192`, `flags == 0`, and the text
  must satisfy `cs_preset_settings_valid()` (`KEY: value` per line, key
  `[A-Z0-9_]{1,24}` unique, printable ASCII value, no empty/trailing line).
- A malformed `PST1` payload is ignored (the base preset loads with no
  settings; scenes are unaffected) — a damaged settings section never blocks
  loading the preset. A malformed section is not rewritten until that slot is
  saved.
- `cs_slot_t` carries `settings[193]` (NUL-terminated, empty = none).
  `serialize_slot()` writes `PST1` from it, and `parse_slot()` fills it; so
  every save path (plain SAVE, Save-As, rename, scene edit) preserves the
  document rather than relying on unknown-section retention.
- Cap-agnostic: `payload_len` and `text_len` are `u16`; changing the text cap
  later is a constant/buffer change, not a format change (bounded by
  `CS_RECORD_BUF` 2048 and the store payload space). Over-cap records fail with
  `FULL` and leave the stored preset intact.
- The whole record (FX + scenes + settings) must fit `CS_RECORD_BUF` 2048;
  worst-case validation is checked on save.

### 3.3 Lifecycle

- Settings are per preset **slot**, independent of scenes; scene switching
  never modifies them.
- Preset SAVE preserves settings; SAVE-AS copies them to the target slot;
  rename preserves them; clear/empty slot clears them.
- Editing settings saves immediately through `SET_PRESET_SETTINGS` and does
  **not** mark the live preset dirty or trigger a preset SAVE.
- Preset JSON export includes `settings` when non-empty as a key/value object
  (`{"FADE_SPEED": "250", "OTHER": "value"}`) derived from the stored text;
  import replaces the slot's settings only when the field is present (older
  exports without it leave existing settings unchanged). Import expects the
  JSON key/value object form; object keys/values are validated with the same
  generic/key-specific rules.
- Full box backup/restore includes the raw `PST1` section via app-store pages.

## 4. Recognized keys

### 4.1 `FADE_SPEED`

- Value: whole decimal milliseconds, **0–3000** (web-editor-only validation;
  the box also rejects/ignores invalid values).
- Web-editor display label: **Scene Fade Speed** (the stored key remains
  `FADE_SPEED`; the editor always displays the label when one is defined).
- Web-editor help text (page only, not stored): “Scene Fade Speed: when scene
  is changed, this fades the changed scene parameters. Enter value in ms
  (0-3000).”
- Device behavior: when `FADE_SPEED` is present with a valid non-zero value
  **and optional scenes exist**, switching scenes adjusts the changed
  parameters gradually over the given time. All changed parameters interpolate
  **simultaneously** (time-based linear interpolation in Q space, updated each
  app frame); enabled on/off flags still apply immediately (they require one
  graph commit). The fade starts from the currently live values, so switching
  again mid-fade retargets from the current intermediate values. A manual
  parameter edit or SAVE finishes the fade at its target first.
- If `FADE_SPEED` is zero, absent, or invalid, scene switching behaves exactly
  as before (instant change). Unknown keys are disregarded when the preset is
  loaded (but preserved in the stored document).

## 5. Web-editor protocol (WX SysEx)

Commands after `0x21`:

- `WX_CMD_GET_PRESET_SETTINGS` (`0x22`)
  - Request: `slot` u32, `start` u32, `count` u32.
  - Reply: `slot` u8, `total` u32, `max` u32 (`192`), `start` u32, `count`
    u8, then `count` ASCII document bytes (at most 96/request from the editor,
    at most 192/request accepted by the box; replies stay BLE-safe).
  - `start > total` returns `ARG`; empty/unused slot returns `total = 0`.
  - For the active slot the box returns its RAM mirror (immediately reflecting
    just-saved settings); other used slots are read from their stored record.
- `WX_CMD_SET_PRESET_SETTINGS` (`0x23`)
  - Request: `slot` u32, `len` u32, then `len` raw ASCII document bytes
    (exact remaining request length; `len <= 192`).
  - Reply: `slot` u8 on success. Status `ARG` for malformed document/length,
    `FULL` when over cap, `FAILED` for an unused slot or while the store is
    busy (the store write is queued through the normal stepped path).
  - A blank document (`len = 0`) clears the `PST1` section entirely.
- Lengths are five-byte `wx_put_u32` values; string bytes are printable ASCII
  / `\n`.

## 6. Web editor UI (`editor/index.html`, including `?demo=1` fake)

- **Preset Settings** section appears after **Add an effect**.
- Shows the active preset's saved settings as a list; each entry has **Edit**
  (a prompt dialog to change the value) and **Delete** buttons.
- **Add Preset Setting** button opens a form with:
  - **Name** dropdown of predefined keys (currently only **Scene Fade
    Speed**, stored as `FADE_SPEED`), with the selected key's web-only help
    message shown below it. The editor displays each key's `label` when
    defined, falling back to the raw key;
  - **Value** text field;
  - Add / Cancel buttons. Keys already set cannot be added again (dropdown
    filters them and the editor validates uniqueness).
- Key-specific validation (web only): `FADE_SPEED` must be a whole number from
  0 to 3000; generic validation (key/value syntax and 192-byte total) is
  mirrored in both editor and box.
- If the active slot is empty, the section says to save the preset first
  (settings are stored on a saved preset). Editing/saving settings does not
  dirty the live chain.
- `?demo=1` `FakeBox` mirrors `GET/SET_PRESET_SETTINGS`, per-slot persistence,
  generic validation and unused-slot rejection.
- Preset export/import includes the `settings` document as described in §3.3.
- `sw.js` cache name bumped when the page changes.

## 7. Human-readable representation

Conceptual JSON view (not the literal on-flash encoding). Only the raw text
document is stored/sent; `entries` is a derived view.

### 7.1 Preset with Preset Settings

```json
{
  "record": "RCS2",
  "version": 3,
  "name": "Ambient Pad",
  "bypass": false,
  "sections": [
    {
      "type": "RFX1",
      "version": 1,
      "effects": [
        {
          "kind": 1,
          "engine": 2,
          "variant": 0,
          "enabled": true,
          "model": 0,
          "parameters": [32768, 49152]
        }
      ]
    },
    {
      "type": "RSN1",
      "version": 1,
      "presentMask": "0b0001",
      "scenes": {
        "S2": {
          "effects": [
            { "effect": 0, "enabled": true, "parameters": { "0": 40000, "1": 20000 } }
          ]
        }
      }
    },
    {
      "type": "PST1",
      "version": 1,
      "textLength": 15,
      "text": "FADE_SPEED: 250"
      // derived by parsing "text" — not stored separately:
      // entries: [ { "key": "FADE_SPEED", "value": "250" } ]
    }
  ],
  "crc32": "…"
}
```

### 7.2 Preset without Preset Settings (blank)

No `PST1` section is emitted; the record is identical to the lean v3 record:

```json
{
  "record": "RCS2",
  "version": 3,
  "name": "Clean Lead",
  "bypass": false,
  "sections": [
    { "type": "RFX1", "version": 1, "effects": [] }
  ],
  "crc32": "…"
}
```

### 7.3 On-flash section example

```
PST1 section header: type "PST1", payload_len = 17, version = 1, flags = 0
payload: text_len = 15 (u16 LE), "FADE_SPEED: 250"
```

## 8. Implementation checklist (completed in 0.2.160)

- [x] `PST1` section load/save in `chain_store.c`; `cs_slot_t.settings`; generic
      `cs_preset_settings_valid()`.
- [x] `WX_CMD_GET_PRESET_SETTINGS` / `WX_CMD_SET_PRESET_SETTINGS` in `chain.c`;
      active-slot RAM mirror and store preservation across SAVE/Save-As/rename.
- [x] `FADE_SPEED` parsing and simultaneous scene-parameter interpolation.
- [x] Web editor list, Edit/Delete, Add Preset Setting form, `FADE_SPEED` help
      and 0–3000 validation, no duplicate keys, `?demo=1` fake, export/import.
- [x] Version bump 0.2.160, `manual.md` Changes/Complete Manual,
      `PRESET-FORMAT.md`, `editor/sw.js` cache v25.
