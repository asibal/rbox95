# Preset Settings — Specification

Status: **planned / not implemented** (working draft).

The preset record format v3 Greenfield section envelope (`PRESET-FORMAT.md`) is
implemented; this feature's optional section and web-editor UI are not.

Applies to: rbox95 preset record format v3 (`src/chain_store.c` /
`src/chain_store.h`), web-editor protocol handling in `src/chain.c`, and the
web editor (`editor/`, including its `?demo=1` fake).

## 1. Purpose

Preset Settings are optional, extra key/value settings that belong to an
individual preset slot (for example `TRAIL1: delay,mix,90`). They are edited
**only in the web editor**; the device UI does not show or edit them.

The box stores the settings as an opaque document: it validates only shape
(size, printable ASCII, line syntax) and never interprets keys or values.
That way new settings can be introduced later without a box-side change unless
a box feature actually consumes that key.

## 2. Data format

Canonical document: plain ASCII text, one entry per line, lines separated by
`\n` (LF, no CRLF), no trailing newline and no empty lines:

```
TRAIL1: delay,mix,90
```

- Split each line on the **first** `:`.
- Key: `[A-Z0-9_]{1,24}`; unique within the document. The web editor
  normalizes typed/pasted keys automatically: lowercase letters `a–z` become
  uppercase `A–Z`, and every character outside `A–Z`, `0–9`, `_` becomes `_`
  (for example `trail-1` → `TRAIL_1`, `trail.mode` → `TRAIL_MODE`).
- Value: printable ASCII `0x20–0x7E`; may contain commas, spaces and colons
  (the text after the first `:` is the complete value). CSV is a value
  convention, not something the box enforces.
- Entry order is preserved. Unknown keys are preserved by both the box and
  the web editor — a key the current editor does not recognize must never be
  dropped on read/edit/write.
- Key semantics are versioned in the key name itself (e.g. `TRAIL2` replaces
  `TRAIL1`); the box does not enforce semantic versions.
- Maximum document size: **192 bytes** of text including line separators.
  The limit is reported by the box so the editor does not hardcode it.
- Over-cap or malformed requests are rejected (`FULL`/`ARG`), never truncated.

### 2.1 Blank / absent settings (optionality rule)

Preset Settings are **purely optional** and must not change the existing
saved preset record when unused:

- If the web editor's Preset Settings textbox is **blank** (empty or
  whitespace-only), nothing is added to the saved preset: no settings section
  is stored, and the slot record is byte-for-byte the same as a format v3
  record without settings (only the `RFX1` FX section and optional `RSN1`
  scenes section — same length, same CRC32).
- A preset with no settings loads and saves with no preset-settings section;
  the base preset structure is untouched.
- Saving a blank textbox never creates an empty settings section and never
  rewrites other preset data just to record "no settings".
- Clearing the textbox for a preset that currently has settings removes the
  settings section (the record shrinks back to the lean form).
- Absence of the section means "no Preset Settings", identical to a blank
  document; no default values are implied.

## 3. Storage in the v3 Greenfield record

Preset Settings live on the box, attached to a preset **slot** (not to a scene,
not in browser storage). They are an optional section in the slot record's
existing v3 section table (`PRESET-FORMAT.md`) — not a trailing append, not a
separate directory entry and not an extension record.

```
[RCS2 envelope + name] [RFX1 FX] [RSN1 scenes?] [PST1 settings?] [CRC32]
```

Because the v3 envelope is order-independent and length-prefixed, adding this
section does not change the envelope, directory (`RCD1` v2), settings region
(`RCH3` v2), catalog (`RCC1`) or extension (`REX1`) formats. With no settings
the record is byte-for-byte identical to a plain v3 record.

### 3.1 Section header and payload

Section type **`PST1`** (4CC bytes `50 53 54 31`; little-endian constant
`0x31545350U`), section **version 1**, using the standard 8-byte v3 section
header:

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | Section type `PST1` |
| 4 | 2 | `payload_len` = `2 + text_len` |
| 6 | 1 | Section version = `1` |
| 7 | 1 | Section flags = `0` (reserved) |
| 8 | 2 | `text_len` (bytes of document text) |
| 10 | `text_len` | Document text (`\n`-separated entries) |

Payload layout (offsets relative to the section payload):

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | `text_len` (bytes of document text) |
| 2 | `text_len` | Document text (`\n`-separated entries) |

The section is omitted entirely when the document is blank; a store without
any Preset Settings has no `PST1` section and zero extra bytes. A non-blank
section adds 10 bytes of overhead (8-byte generic section header + 2-byte
`text_len`) plus the document bytes.

### 3.2 Parsing, validation and forward compatibility

- The v3 parser already walks sections in any order by `payload_len`; the
  `PST1` section is collected alongside `RFX1` and `RSN1` and parsed after the
  required FX section (it does not depend on scenes or vice versa).
- At most one `PST1` v1 section may be present; duplicate `PST1` makes the
  record invalid, matching the duplicate rule for `RFX1`/`RSN1`.
- `PST1` v1 validation: `payload_len == 2 + text_len`, `text_len <= 192`,
  `flags == 0`, text is printable ASCII `0x20–0x7E` plus `\n` line separators,
  no NUL/CR, non-empty lines each have the form `key: value` with a valid
  unique key matching `[A-Z0-9_]{1,24}`,
  and no trailing newline. A malformed optional `PST1` payload is ignored
  (the base preset loads with no settings; scenes are unaffected) — a damaged
  settings section must not prevent loading the preset.
- An older build that does not know `PST1` skips it by `payload_len` (it
  loads the base preset), but the current v3 parser does **not** carry
  unknown sections across a re-serialization: if such a build saves that
  preset, the `PST1` section is dropped. This is the documented v3 behavior
  until a box feature owns the section.
- Once implemented, `cs_slot_t` carries the settings text so **every** save
  path (plain SAVE, Save-As, rename, any scene edit) serializes `PST1` from
  `cs_slot_t` and loading populates `cs_slot_t` from `PST1`; a plain SAVE must
  never rely on raw unknown-section bytes surviving. This is the one place
  future code must not rely on today's drop-unknown behavior.
- Cap-agnostic: `payload_len` and `text_len` are `u16`, so raising the text cap
  later is a constant/buffer change, not a format change (still bounded by
  `CS_RECORD_BUF` 2048 and the store payload space). Worst-case record
  validity is checked on save; an over-cap record returns `FULL`.

### 3.3 Lifecycle

- Settings are per preset **slot**, independent of scenes; scene switching
  never modifies them.
- Preset SAVE leaves the slot's settings untouched (and preserves them).
- SAVE-AS copies settings from the source slot to the target slot.
- Rename preserves settings.
- Clear slot / empty slot clears settings.
- Editing settings saves immediately through its own command and does **not**
  mark the live preset dirty or trigger a preset SAVE.
- Preset JSON export/import includes an optional `settings` document. If an
  older export lacks the field, importing leaves existing slot settings
  unchanged; if present, it replaces them.
- Full box backup/restore already covers the settings via raw store pages.

## 4. Human-readable representation

This is a conceptual JSON view of the logical preset, **not** the literal
on-flash encoding. Only the raw section text (`text`) is stored and sent over
the protocol; `entries` shown below is a derived view produced by parsing
`text` (key/value pairs are never stored separately).

### 4.1 Preset with Preset Settings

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
            {
              "effect": 0,
              "enabled": true,
              "parameters": { "0": 40000, "1": 20000 }
            }
          ]
        }
      }
    },
    {
      "type": "PST1",
      "version": 1,
      "format": "lines",
      "textLength": 45,
      "text": "TRAIL1: delay,mix,90\nTRAIL1_MODE: normal"
      // derived by parsing "text" — not stored separately:
      // entries: [
      //   { "key": "TRAIL1",      "value": "delay,mix,90" },
      //   { "key": "TRAIL1_MODE", "value": "normal" }
      // ]
    }
  ],
  "crc32": "…"
}
```

### 4.2 Preset without Preset Settings (blank textbox)

No `PST1` section is emitted; the record is identical to the lean v3 record:

```json
{
  "record": "RCS2",
  "version": 3,
  "name": "Clean Lead",
  "bypass": false,
  "sections": [
    {
      "type": "RFX1",
      "version": 1,
      "effects": [
        {
          "kind": 1,
          "engine": 1,
          "variant": 0,
          "enabled": true,
          "model": 0,
          "parameters": [0, 65535]
        }
      ]
    }
  ],
  "crc32": "…"
}
```

Clearing an existing settings textbox returns the record to this form: the
`PST1` section disappears and the slot size/CRC match a preset that never had
settings.

### 4.3 Example on-flash bytes (conceptual section view)

```
RCS2 header + "Ambient Pad"
  RFX1 section: 8-byte header + FX payload
  RSN1 section: 8-byte header + scenes payload
  PST1 section: 8-byte header, payload_len=47, version=1, flags=0,
                text_len=45, "TRAIL1: delay,mix,90\nTRAIL1_MODE: normal"
CRC32 (whole record)
```

## 5. Web-editor protocol (WX SysEx)

New commands after `0x21` (0x22/0x23 IDs are currently free):

- `WX_CMD_GET_PRESET_SETTINGS` (`0x22`): request `slot`, `start` (u32, byte
  offset), `count` (u32); reply carries `slot` (u8), `total` (u32), `start`
  (u32), and the requested document bytes (capped so one reply frame stays
  within the existing BLE-safe limits). Chunked from the first version so a
  larger cap later is additive, not breaking. The reply also reports the box's
  current maximum document size (cap) for editor validation.
- `WX_CMD_SET_PRESET_SETTINGS` (`0x23`): offset/chunk-capable replacement of
  the whole document for a slot; the final chunk commits atomically. A blank
  document clears the `PST1` section entirely. Requests are bounded by the
  existing request budget.
- Lengths are encoded as fixed five-byte `wx_put_u32` values; the box
  validates the complete document before committing (malformed/over-cap
  returns `ARG`/`FULL`, never partial writes). Empty slot/greater slot returns
  `ARG` unless open decision below allows empty slots.

## 6. Web editor (`editor/`, including `?demo=1` fake)

- A **Preset Settings** area/panel in the preset section, edited per slot.
- Generic `KEY: value` editing/validation; unknown keys are kept; the blank
  textbox means no settings and causes no change to the stored preset format
  (see §2.1).
- Keys are normalized automatically as they are typed or pasted: lowercase
  `a–z` → `A–Z`; any other invalid character/symbol (anything outside
  `A–Z`, `0–9`, `_`) → `_`. The same normalization applies when importing
  Preset Settings from JSON. The box validates the final `[A-Z0-9_]{1,24}`
  key format on receipt.
- Editing is independent of the chain Save Preset flow; saving settings does
  not dirty the live preset.
- The `?demo=1` fake mirrors both commands, per-slot persistence and the
  blank = no-op/clear behavior.
- `sw.js` cache name bumps when editor assets change.

## 7. Rollout checklist

1. Implement `PST1` load/save in `src/chain_store.c` and add the settings text
   to `cs_slot_t`; implement `GET/SET_PRESET_SETTINGS` in `src/chain.c`.
2. Implement the web editor panel and fake.
3. Tests: blank textbox leaves slot record byte-identical; non-blank record
   round-trip including section order/CRC; malformed `PST1` ignored with base
   and scenes intact; key normalization (lowercase → uppercase, invalid
   characters → `_`, 24-char limit) on type/paste/import; scene switching and
   SAVE/Save-As/rename/clear behavior; over-cap rejection; reboot persistence;
   Web Manager backup/import; old `PST1` drop behavior documented; WX chunking
   and `?demo=1` fake.
4. Bump `resona.project.json` version; add a `manual.md` Changes line and
   update `PRESET-FORMAT.md`/this spec's status when implemented.

## 8. Open decisions

- Whether a box feature will consume keys such as `TRAIL1`; storage/protocol
  are the same either way.
- Whether settings may be set on an empty slot, or only on used slots.
- Exact cap (currently planned 192 bytes; a smaller 112-byte cap would fit a
  single 127-byte BLE-MIDI SysEx frame, while the chunked protocol keeps both
  options open).
