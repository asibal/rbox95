# Preset Settings — Specification

Status: **planned / not implemented** (working draft). The preset record
format v3 Greenfield envelope (`PRESET-FORMAT.md`) is implemented; this
feature's section is not.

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

Canonical document: plain ASCII text, one entry per line:

```
TRAIL1: delay,mix,90
```

- Lines are separated by `\n` (LF); no CRLF.
- Split each line on the **first** `:`.
- Key: `[A-Za-z0-9_.-]{1,24}`; unique within the document.
- Value: printable ASCII `0x20–0x7E`; may contain commas, spaces and colons.
  CSV is a value convention, not something the box enforces.
- Entry order is preserved. Unknown keys are preserved by both the box and
  the web editor — a key the current editor does not recognize must never be
  dropped on read/edit/write.
- Key semantics are versioned in the key name itself (e.g. `TRAIL2` replaces
  `TRAIL1`); the box does not enforce semantic versions.
- Maximum document size: **192 bytes** of text (including line separators).
  The limit is reported by the box so the editor does not hardcode it.
- Over-cap or malformed requests are rejected (`FULL`/`ARG`), never truncated.

### 2.1 Blank / absent settings (optionality rule)

Preset Settings are **purely optional** and must not change the existing saved
preset format when unused:

- If the web editor's Preset Settings textbox is **blank** (empty or
  whitespace-only), nothing is added to the saved preset: no settings section
  is stored, and the slot record remains byte-for-byte the same as a format v3
  record without settings (only `RFX1` and optional `RSN1` sections).
- A preset with no settings loads and saves with no preset-settings section;
  the base preset structure is untouched.
- Saving a blank textbox never creates an empty settings section and never
  rewrites other preset data just to record "no settings".
- Clearing the textbox for a preset that currently has settings removes the
  settings section (the record shrinks back to the existing lean form).
- Absence of the section means "no Preset Settings", identical to a blank
  document; no default values are implied.

## 3. Storage

Preset Settings live on the box, attached to a preset **slot** (not to a scene,
not in browser storage).

### 3.1 Future envelope section

Preset Settings will be an **optional section in the v3 section table**
(`PRESET-FORMAT.md`), alongside `FX` (`RFX1`) and `SCENES` (`RSN1`) — not a
trailing append:

```
[RCS2 envelope + name] [RFX1] [RSN1 scenes?] [PST1 settings?] [CRC32]
```

Proposed section type `PST1`, version 1. Payload:

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | `text_len` (bytes of document text) |
| 2 | `text_len` | Document text (`\n`-separated entries) |

The section header's `payload_len` is `2 + text_len`. The section is omitted
entirely when the document is blank; a store without any Preset Settings has
no `PST1` section and zero extra bytes.

Cap-agnostic rules:

- `payload_len` is `u16` and `text_len` is `u16`; raising the text cap later
  is a constant/buffer change, not a format change (still bounded by
  `CS_RECORD_BUF` 2048 and the store size).
- Worst-case record validity must be checked on save; an over-cap record
  returns `FULL`.
- The v3 parser is order-independent and skips unknown section types by
  length, so the section can be added without changing the envelope.

RAM: `cs_slot_t` carries the settings text so existing slot load/save
serialization round-trips it unchanged.

### 3.2 Lifecycle

- Settings are per preset slot, independent of scenes; chapter/scene switching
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

Implementation note: the v3 envelope currently skips unknown sections and
does not preserve them on re-serialization. When the `PST1` section is added,
loading a record MUST populate the `cs_slot_t` settings field from that
section and saving MUST write the section back from `cs_slot_t` on every save
path (plain SAVE, Save-As, rename); a plain SAVE must never rely on raw
unknown-section bytes surviving.

## 4. Web-editor protocol (WX SysEx)

New commands after `0x21`:

- `WX_CMD_GET_PRESET_SETTINGS` (`0x22`): request `slot`; reply carries the
  slot, `total` length and document bytes (chunk/offset capable from the first
  version so a larger cap later is additive, not breaking).
- `WX_CMD_SET_PRESET_SETTINGS` (`0x23`): replaces the whole document for a
  slot atomically; a blank document clears the section entirely. Request
  framing is bounded by the existing request budget, with offset/chunk support
  if the cap can exceed one frame.

Lengths are encoded as fixed five-byte `wx_put_u32` values. The box reports
its current maximum document size so the editor can validate against it.

## 5. Web editor

- A **Preset Settings** area/panel in the preset section, edited per slot.
- Generic `KEY: value` editing/validation; unknown keys are kept.
- Blank textbox means no settings and causes no change to the stored preset
  format (see §2.1).
- Editing is independent of the chain Save Preset flow.
- The `?demo=1` fake mirrors both commands, per-slot persistence and the
  blank = no-op/clear behavior.
- `sw.js` cache name bumps when editor assets change.

## 6. Rollout checklist

1. Implement storage (`chain_store.h/.c`) + protocol (`chain.c`) + web editor
   (`editor/index.html`) and fake.
2. Tests: blank textbox leaves slot record byte-identical; no-settings preset
   round-trip; cap/no-cap clear; save/scene switch/Save-As/rename/clear
   behavior; reboot persistence; backup/import; v3 envelope section
   add/skip behavior.
3. Bump `resona.project.json` version and add a `manual.md` Changes line.
4. Update this spec's status when implemented.

## 7. Open decisions

- Whether a box feature will consume keys such as `TRAIL1`; storage/protocol
  are the same either way.
- Whether settings may be set on an empty slot, or only on used slots.
