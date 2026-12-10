# Feature request: `entry_pack_id()` — enumerate installed RPK effects by their real ID

**To:** Resona Box firmware/platform team
**From:** the `box3` Box App (`org.example.box3`) project
**Date:** 2026-12-11
**Status:** SDK side complete (1.1.0, see below); firmware implementation requested.
**Dependencies:** none for existing Apps — this is a backward-compatible tail extension.

## Summary

Please add one function to `resona_platform`:

```c
int (*entry_pack_id)(uint32_t entry, char *id, uint32_t cap);
```

appended **after `effects_status`** as the last field of the struct. It returns the
reverse-DNS pack ID (e.g. `org.example.jclones-datube`) stored in an installed RPK's
metadata, so a Box App can enumerate every installed RPK effect and pass the ID to
`effect_create()` — with no per-pack knowledge compiled into the App.

This is the exact declaration already published in SDK 1.1.0
(`include/resona/platform.h`, pinned in this project's `resona.sdk.lock`,
sha256 `8af5b67d…`). The host/preview model and docs are done; only the firmware
implementation is missing. **The offset must match the SDK header: appended after
`effects_status`, nothing inserted or reordered, `RESONA_PLATFORM_VERSION` stays 1,
and `P->size` grows accordingly.**

## Problem

Apps that own the audio graph (`effects_begin()`) build chains from
`resona_effect_source` values. For a pack, the source needs the pack's reverse-DNS
**ID string** (up to 60 chars):

```c
fx.pack("org.example.warm-drive", "", crc32);
```

But the only enumeration API, `entry_count()` / `entry_info()`, returns
`resona_entry_info.name[24]` — a display or file name. That cannot be turned into an
ID in general:

- Display names carry no ID information: on a real box (firmware 1.05) installed
  packs list as `Digital Delay`, `Spring Reverb`, `comp1`, `tremolo1`,
  `JClones_DaTube`, … whose IDs are `org.example.delay`, `org.example.spring`,
  `org.example.comp1`, `org.example.tremolo1`, `org.example.jclones-datube`, …
- IDs can be longer than the 24-byte field anyway
  (`org.resona.example.velvet-comb` is 30 chars).

Today `box3` works around this with a compiled name→ID catalog for known packs
(fallback path). Every newly released RPK then needs an **App update** before users
can add it to an App-owned chain — including via the web editor, which reads the
same device-side list. That coupling is what this request removes.

## Requested contract

```c
/* Tail extension (SDK 1.1.0): reverse-DNS ID of an installed pack entry.
 *
 * entry: RESONA_ENTRY(RESONA_ENTRY_PACK, pool), as returned by entry_info.
 * id:    output buffer, NUL-terminated on success.
 * cap:   bytes available in id; must be at least strlen(id)+1.
 *
 * Returns RESONA_OK, or:
 *   RESONA_ERR_ARG          not a pack entry, unknown entry, or cap too small
 *   RESONA_ERR_PACK_FORMAT  stored pack metadata is invalid
 *   RESONA_ERR_STORAGE      the entry could not be read
 *   RESONA_ERR_UNSUPPORTED  old firmware (pointer is NULL)
 */
int (*entry_pack_id)(uint32_t entry, char *id, uint32_t cap);
```

Semantics:

- Return the ID **stored in the pack's metadata** — never the display name or file
  name. (Creator Lab already reads these identities from the same pool store for
  its pack listings, so the data is available on-device.)
- `id` is written only on success, NUL-terminated. On any error, write no partial
  ID (leave the caller's buffer untouched).
- A too-small `cap` is `RESONA_ERR_ARG` — never truncate an ID into a buffer that
  cannot hold it. Apps are expected to pass `RESONA_EFFECT_NAME_BYTES + 1` (61).
- Non-pack entries (AMP/NAM/IR models), unknown pool indices, and NULL `id` are
  `RESONA_ERR_ARG`.
- Stored metadata that is invalid/corrupt is `RESONA_ERR_PACK_FORMAT`.
- A pack built for another target still returns its ID successfully;
  `effect_create()` will later report `RESONA_ERR_PACK_TARGET`. Do not pre-filter.
- **Do not pin, load, activate, or benchmark the pack.** This is a bounded metadata
  read only: no DSP, no allocation, no mutation. Control-thread only, matching the
  other storage calls.

## ABI and compatibility rules

- Append after `effects_status`; keep `RESONA_PLATFORM_VERSION` at 1. This is a
  tail extension, not a breaking change: existing field offsets do not move, and
  `sizeof(resona_platform)` grows by one pointer.
- Old Apps compiled against 1.0.0 must keep booting on new firmware: they only see
  a larger `P->size` and ignore the tail. (Please verify this explicitly — see tests.)
- New Apps must feature-detect before calling, checking `P->size` reaches the
  field before dereferencing it, so they keep working on old firmware:

```c
if (P->entry_pack_id &&
    P->size >= offsetof(resona_platform, entry_pack_id) +
               sizeof(P->entry_pack_id)) {
    int rc = P->entry_pack_id(entry, id, sizeof(id));
}
```

- `P->size` must accurately report the firmware's struct size. Apps rely on it as
  the bounds guarantee for the tail field.

Extending `resona_entry_info` with an `id` field instead is **not** viable: old
Apps pass buffers sized for the 1.0.0 struct and would be overrun. A tail function
is the only safe additive change.

## Consumer status (already shipped)

- **SDK 1.1.0**: header field + contract added, host model implemented
  (`host/program_model.inc`), `resona::Effects` accepts tail-sized platforms,
  docs updated (`docs/resona/box-apps.md`, “Installed pack IDs”), host test app
  `tests/pack_identity` added.
- **box3**: feature-detects the call, enumerates packs by real ID when present,
  and falls back to its compiled catalog on current firmware (1.05). The box
  picker and the web editor's pack list are already dynamic — **once firmware
  ships this call, automatic detection works with zero App changes**, including
  for RPKs released after this request.

## Acceptance tests requested

Device:

1. Install two different RPKs; `entry_pack_id()` returns two distinct correct IDs.
2. A 1-byte output buffer returns `RESONA_ERR_ARG` and leaves the buffer untouched.
3. A model (AMP/NAM/IR) entry returns `RESONA_ERR_ARG`.
4. A corrupt/unreadable pack returns `RESONA_ERR_PACK_FORMAT` (or `ERR_STORAGE`
   for a genuine read failure), without crashing the caller.
5. A pack for another target still returns its ID; `effect_create()` then reports
   `RESONA_ERR_PACK_TARGET`.
6. An App compiled against SDK 1.0.0 still boots and runs on the new firmware.
7. box3 (current release) on the new firmware lists every installed RPK as
   addable in its picker and web editor **without** any catalog entry, and each
   can be added at any chain position and heard.
8. Regression: box3 on current (1.05) firmware still boots, uses its catalog
   fallback, and never reads past `P->size`.

Host (already covered by `tests/pack_identity` against the SDK host model):
fixture IDs resolve, short-buffer and non-pack refusals behave as above, and a
1.0.0-sized mock platform selects the fallback path.

## Impact if not implemented

Every new RPK effect requires a hand-verified name→ID entry (and an App release)
before App-owned chains — on the box UI and in the web editor — can use it.
App developers cannot ship generic “install any effect” features, and users must
wait for App updates that have nothing else to do with the new pack. The fix is
one bounded metadata read on the platform side; the SDK and Apps are ready.
