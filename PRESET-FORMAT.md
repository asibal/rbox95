# Preset Record Format v4 (Greenfield Section Envelope)

> **Contract:** the exported human-readable preset JSON (web editor **Export Preset** /
> **Export All Presets (zip)** / **Import Preset**) is the durable, user-owned backup
> format and outranks this internal device record format. Internal records (`RCS2`, etc.)
> are implementation details that may evolve; exported files must stay simple, readable,
> consistent, and self-describing (data-structure format/version, optionally Box/app
> version), and importable across updates. Unlike Device Manager backup/restore (raw storage,
> generally tied to the exporting Box/app version), preset import must not be blocked solely
> by a version mismatch, though success is not guaranteed on every Box/app version; attempt
> best-effort import and report skipped/unsupported parts. Prefer additive/optional fields
> and tolerant import, and never silently break older exported files unless explicitly
> directed. Changes to this record format must keep export/import working and preserve
> backward-compatible import.

Status: **implemented in 0.2.157; field-range validation tightened in 0.2.158; `PST1` preset settings added in 0.2.160 (typed TLV payload v2 in 0.2.163)** (`src/chain_store.c` / `src/chain_store.h`).
Applies to the preset slot records stored in the App's 4 KiB `app_store`.
The settings region, slot directory and auxiliary blobs keep their existing
format below (they are not part of the preset-record format change).

This is a fresh preset record format. Old v2 (`RCS1`) preset records are
migrated once at boot to the current `RCS2` v4 format (see
[Old records and the device store](#old-records-and-the-device-store));
any old record that cannot be migrated is ignored and reads as a blank slot.
Preset Settings are **not** implemented in this change; the envelope is
designed so additive sections (such as a future Preset Settings document)
can be added without changing the record framework.

## Store layout (for context)

The App store is 4 KiB (little-endian, no heap; records are byte buffers).

| Region | Offset | Format |
|---|---|---|
| Settings | 0 | 128 bytes, magic `RCH3` (`RCH3`), version 2, fields at fixed byte offsets, CRC32 at offset 124. **Unchanged.** |
| Slot directory | 128 | 16-byte header: magic `RCD1`, version 2, capacity byte, CRC32 of entries at offset 12; followed by 16-byte entries: `u16 offset`, `u16 length`, `u32 crc32`, `u8 state`, `u8 version`, 6 pad. **Unchanged.** |
| Payload area | 368 (with 14 entry capacity) | Variable-length slot records (`RCS2`, this document), the user catalog blob (`RCC1`), and the legacy extension entry (`REX1`). |

- Preset slots are directory entries `0..11`. Entry `12` is the user
  catalog; entry `13` is the extension record (custom MIDI map).
- The directory is written last on every save as the commit point; the
  existing stepped-write behavior (`cs_save_*` queue + `cs_pump`) is
  unchanged.
- A slot with no record is empty. A slot whose record fails validation is
  treated as empty in RAM; its bytes are not modified until that slot is
  saved.
- Little-endian integers. CRC32 uses the standard reflected polynomial
  `0xEDB88320`, initial value `0xFFFFFFFF`, final XOR `0xFFFFFFFF`; it covers
  every record byte before the trailing CRC32 field.

## Record envelope (`RCS2`)

No Preset Settings or other optional feature exists yet; the required `FX`
section and optional `SCENES` section are wrapped by this envelope.

### Envelope header

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | Magic `RCS2` (bytes `52 43 53 32`) |
| 4 | 1 | Record version: `4` |
| 5 | 1 | Whole-chain bypass (`0`/`1`) |
| 6 | 1 | `name_len` (0–15 bytes) |
| 7 | 1 | Reserved flags, must be `0` |
| 8 | 2 | `total_len` — whole record length in bytes, including this header, name, all sections and the trailing CRC32 |
| 10 | `name_len` | Preset name bytes (ASCII, not NUL-terminated on flash) |
| 10 + `name_len` | … | Sections, back-to-back (see below) |
| `total_len` − 4 | 4 | CRC32 over bytes `[0, total_len - 4)` |

Length limits: `total_len` is `u16` and records must fit the
`CS_RECORD_BUF` cap of **2080 bytes** (2048 bytes plus the section-header
growth from converting a maximum-size old `RCS1` record) and the store payload space. The
directory entry's CRC32 equals the record's trailing CRC32.

### Section header

Every section starts with an 8-byte header:

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | Section type (4CC magic) |
| 4 | 2 | `payload_len` — bytes of payload following this header |
| 6 | 1 | Section version |
| 7 | 1 | Section flags, reserved (must be `0` for known sections) |
| 8 | `payload_len` | Section payload |

Sections are self-describing and **order-independent**; the parser collects
known sections by type and skips unknown types by `payload_len`. Unknown
section bytes are ignored on load and are not preserved by this build when a
record is re-serialized (there is no unknown-section payload carried in
`cs_slot_t` yet).

Current section types and versions:

| Type | 4CC | Version | Requirement |
|---|---|---|---|
| FX | `RFX1` | 1 | Required, exactly one |
| SCENES | `RSN1` | 1 | Optional, at most one |
| PRESET_SETTINGS | `PST1` | 1 | Optional, at most one (`PRESET-SETTINGS-SPEC.md`) |

Parser rules for the envelope and sections:

- `magic`, `version` (4), bypass (`0`/`1`), reserved flag (`0`),
  `total_len == record length` and the CRC32 must all match.
- `name_len <= 15` and the name must fit before the CRC.
- Every section header must fit before the CRC and
  `payload_len` must fit within the record; the sections must consume the
  record exactly up to the CRC.
- A known section type with an unsupported version, or an unknown type, is
  skipped by `payload_len` (the `FX` section is required, so a record without
  a parseable version-1 `FX` section fails to load).
- A duplicate `FX` or `SCENES` section (supported version) makes the record
  invalid. A duplicate `PST1` v2 section, or one with nonzero reserved flags,
  is treated as malformed settings and ignored (base preset still loads).
- The optional `PST1` version-2 payload is a sequence of entries
  `{u8 key_id, u8 value_len, u8 value[value_len]}`, all bytes 7-bit safe,
  unique non-zero key IDs, total <=192 bytes (see `PRESET-SETTINGS-SPEC.md`).
  Invalid/malformed settings content is ignored (base preset loads with no
  settings). Legacy `PST1` version-1 text sections are skipped as unknown;
  saving that slot overwrites them with the v2 payload (no migration).
- A malformed `SCENES` payload is ignored and the base preset loads with no
  optional scenes (same rule as `SCENES-SPEC.md §4.2`). Malformed `FX`
  payload makes the record invalid.

## FX section (`RFX1`, version 1)

The effect chain, in play order.

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | `effect_count` (0–8) |
| 1 | 1 | Reserved, must be `0` |
| 2 | … | `effect_count` effect blocks |

Each effect block:

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | `block_len` — length of this block in bytes including the length field (minimum 8) |
| 2 | 1 | `kind`: `1` = factory, `2` = pack/RPK |
| 3 | 1 | `engine`: factory engine number (1–5) for factory; `0` for packs |
| 4 | 1 | `variant` (Gate: `0` = Gate, `1` = Auto Gate) |
| 5 | 1 | `enabled` (`0`/`1`) |
| 6 | 1 | `model` (model index, or `255` = AUTO) |
| 7 | 1 | `param_count` (0–16) |
| 8 | … | Pack identity only when `kind == 2`: `u8 id_len`, `id_len` ASCII bytes of pack ID |
| … | `2 × param_count` | Normalized parameter values `q[]` (`u16` each, 0–65535) |

`block_len` includes the 2-byte length field plus all fields through the
last parameter. Any bytes after the declared parameters inside `block_len`
are reserved for future additive effect fields and ignored on load. The
blocks must consume the FX payload exactly (`pos == payload_len`). Parse
rejects an unknown `kind`, `effect_count > 8`, `enabled` outside `0`/`1`,
`param_count > 16`, a factory `engine` outside 1–5, a pack `engine` other
than `0`, an oversized/truncated block, or missing pack identity bytes.

## SCENES section (`RSN1`, version 1)

Optional S2–S5 scenes using the union/dense encoding from
`SCENES-SPEC.md §4`. Semantics and validation are identical; only the
container changed (the 8-byte generic section header replaces the old
`RSC1` 10-byte header, and the scene payload starts with its 3-byte fixed
header).

Payload layout:

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | `present_mask` — bit0 = S2, bit1 = S3, bit2 = S4, bit3 = S5; nonzero, high bits 0 |
| 1 | 1 | `union_fx_count` (0–8) |
| 2 | 1 | Reserved, must be `0` |
| 3 | … | Union table, one entry per effect with any union difference in ascending effect index |
| … | … | Dense scene blocks in ascending present-scene order |

Union entry:

| Size | Field |
|---|---|
| 1 | `fx_index` (effect position in base chain; ascending, unique) |
| 1 | `flags` — bit0: `enabled` is in the union; bits 1–7 must be 0 |
| 1 | `n_params` (0–16) |
| `n_params` | `param_index[]` (ascending, unique, each < base effect's `param_count`) |

Dense scene block for each present scene:

| Size | Field |
|---|---|
| 2 | `block_len` — includes this field + `scene_no` + dense values |
| 1 | `scene_no` (2–5, matching mask order) |
| … | Dense values in union-table order: for each union effect, `enabled` (`u8` 0/1, only when flags bit0) then `q[param]` (`u16`) for each index in that entry |

Payload length formula:
`payload_len = 3 + Σ_union_fx (3 + n_params) + Σ_present_scenes (3 + Σ_union_fx ((enabled?1:0) + 2·n_params))`.

The whole payload must end exactly at the declared `payload_len`; any
violation ignores the entire scenes section and leaves the base preset
with no optional scenes. The serializer omits the `SCENES` section entirely
when no optional scene is present.

Size example (two effects, two scenes, two union effects with three params
and one enabled flag): `payload_len = 3 + (3+3)+(3+3) + 2×(3+1+6+6) = 47`
bytes; plus 8-byte section header = 55 bytes.

## Limits and interaction with existing rules

- `CS_RECORD_BUF` is **2080 bytes** (2048 plus conversion overhead); a save
  whose serialized record does not fit fails with `RESONA_ERR_FULL` and leaves
  the stored preset intact.
- All preset records plus the catalog and extension blobs share the 4 KiB
  store and the existing compaction rules. No data is silently dropped to
  make room.
- Existing dirty/SAVE/Save-As/rename/scene/chain-lock behavior is unchanged.
  SAVE writes the whole record (FX + scenes); loading reconstructs the same
  `cs_slot_t` fields as before.
- `effect_count`, `param_count` and scene caps remain 8 / 16 / 4 optional
  scenes, as in `SCENES-SPEC.md`.

## Old records and the device store

- The directory format is still `RCD1` version 2, and the settings region is
  still `RCH3` version 2. Existing device settings, user catalog entries and
  custom MIDI map entries continue to load unchanged.
- Slot records written by the released build use the old `RCS1` (v2)
  magic/version. At initial boot the isolated migration module scans all
  preset slots and converts valid `RCS1` v2 records directly to the current
  `RCS2` v4 format, saving each through the normal stepped store path, then
  shows a **Presets migrated** toast.
- A slot that cannot be read, parsed, validated, serialized, or saved is
  ignored that boot and is **not saved**; its old bytes stay on flash and the
  slot reads as blank until it is saved normally. Migration never stops the
  device from being used, crashes, or reboots automatically. It allocates its
  temporary buffers only when old records are found and frees them when done.

## Human-readable representation

This is a conceptual JSON view of the logical preset, **not** the literal
on-flash encoding (the stored form is the compact little-endian binary
record above). White space and comment fields are illustrative only.

Preset without scenes (the lean case):

```json
{
  "record": "RCS2",
  "version": 4,
  "name": "Clean Lead",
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
        },
        {
          "kind": 2,
          "packId": "org.example.delay",
          "enabled": true,
          "model": 255,
          "parameters": [0, 65535]
        }
      ]
    }
  ],
  "crc32": "…"
}
```

Preset with optional scenes (their payload encodes only the union of
parameters/enabled flags that differ from S1, plus dense absolute values for
each present scene):

```json
{
  "record": "RCS2",
  "version": 4,
  "name": "Ambient Pad",
  "bypass": false,
  "sections": [
    {
      "type": "RFX1",
      "version": 1,
      "effects": [
        {
          "kind": 1,
          "engine": 3,
          "variant": 0,
          "enabled": true,
          "model": 255,
          "parameters": [32768, 49152, 16384]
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
    }
  ],
  "crc32": "…"
}
```

A future Preset Settings section would simply appear as another sibling
object in `sections` (type e.g. `PST1`, version 1), omitted entirely when
blank.

## Adding future sections (Preset Settings readiness)

The framework is intentionally generic:

1. Pick a new 4CC section type and version; define its payload layout in a
   spec (e.g. `PRESET-SETTINGS-SPEC.md`).
2. Add a `serialize_<name>_section()` helper using `section_open()` /
   `section_close()`, and emit it only when the feature has data (optional
   sections are omitted when absent, keeping the record lean).
3. Add a `parse_<name>_section()` helper and collect its section pointer in
   the envelope walk (`parse_slot()`), then parse it after FX (or make it
   independent of FX).
4. Add the feature's RAM fields to `cs_slot_t` so the existing slot
   save/load/Save-As paths carry it automatically.
5. Unknown section types continue to be skipped by length, so adding
   sections is additive to the envelope.

## Version history

- **1.0.76** — Boot migration restored as an isolated module: scans all
  preset slots at startup, converts valid `RCS1` v2 records directly to
  `RCS2` v4, saves them immediately, shows **Presets migrated**, and ignores
  any problematic slot without saving it.
- **1.0.30** — Record format v4 (`RCS2`): removed `pack_crc32` from the
  `RFX1` pack effect block; an RPK effect is identified by `pack_id` only.
  Starting clean (no old slot records; old records read as blank).
- **1.0.25** — Temporary preset migration removed; old `RCS1` records remain
  blank and untouched on flash.
- **1.0.14** — Migration resumed/verified per committed slot, `CS_RECORD_BUF`
  2080 for max-size old-record conversion, malformed duplicate/flags-nonzero
  `PST1` ignored instead of rejecting the preset.
- **0.2.164** — Web-editor key name `FADE_SPEED` renamed to `SCENE_FADE_SPEED`
  (key ID 1 and storage bytes unchanged).
- **0.2.163** — `PST1` payload v2 (typed key-ID/value TLV; `SCENE_FADE_SPEED` key
  ID 1 = 16-bit 7-bit-encoded ms). Old v1 text payload ignored.
- **0.2.160** — `PST1` preset settings section implemented (human-readable
  `KEY: value` document) and `SCENE_FADE_SPEED` scene fade.
- **0.2.158** — Parser enforces the documented `bypass`/`enabled` 0–1 range
  and factory engine 1–5 / pack engine 0 ranges; valid records are unchanged.
- **0.2.157** — Record format v3 (`RCS2`) introduced: Greenfield section
  envelope, `FX` (`RFX1`) and optional `SCENES` (`RSN1`) sections. Directory
  (`RCD1` v2), settings (`RCH3` v2), catalog (`RCC1`) and extension (`REX1`)
  formats unchanged. Old `RCS1` slot records are read as blank and left on
  flash until that preset is saved in the new format. No functional changes.
