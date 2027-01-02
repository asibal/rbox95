# RBOX95 — a box app for the Resona Box

You are working on a Resona **box app** (`org.tonio.rbox95`): the box's whole user interface and
operation logic — screen, encoders, presets, MIDI and SysEx handling, settings. The
platform (closed firmware) keeps audio, drivers, storage and safety; the app reaches
everything through the function table in the resolved SDK's `include/resona/platform.h`. One app is
installed on a box at a time.

## Local paths on this machine

These paths are specific to this Mac — quote them in shell commands, as they contain spaces:

- **Resona Lab app / CLI:** the app is `/Applications/ResonaLab.app`; its CLI is
  `/Applications/ResonaLab.app/Contents/MacOS/resona-lab` (1.0.1 when checked). It is **not on
  `PATH`** in agent shells, so a bare `resona-lab ...` fails with "command not found" — always
  invoke the full path for build, preview/simulator, install, `app info`, `sdk status`, and
  every other Lab command. Below, `resona-lab` is shorthand for that full path.
- **"The Resona SDK" means the pinned SDK.** Whenever the user says "the Resona SDK" (or "the
  pinned SDK" / "the project's SDK") with no path or version attached, they mean this project's
  pinned, resolved SDK — the most up-to-date SDK for this project, and the one builds use. It is
  pinned in `resona.sdk.lock` (currently 1.1.0) and located with
  `resona-lab sdk status . --json` (currently the shared cache under
  `~/Library/Caches/Resona Lab/sdks/`). Resolve its path from `sdk status` rather than assuming
  a fixed location; it only changes on an explicit `resona-lab sdk sync .`. No path is ever
  needed in the user's request — "look it up in the Resona SDK" means: run `sdk status`, then
  read that copy's `include/`, `apps/`, `examples/`, etc.
- **Sibling Resona projects:** `/Users/asibal/Documents/Resona Lab/` (this repo's parent folder)
  holds the user's other Resona projects, one folder each: RPK effect/pack projects (e.g.
  `JClones_*`, `reverb2`, `comp1`, `delay1`, `tremolo1`) and other box apps (`blank1`, `box2`,
  `minimal1`). Look there when a task involves a related or installed RPK effect's source, or
  another app's approach. Not every folder there is a Resona project (`resona-web`,
  `JSFXClones`, … also live there) — check for a `resona.project.json`. Do not edit sibling
  projects unless the user asks.
- **"Add support to X effect":** when the user says "add support to \<effect\>", find that
  effect's folder under `/Users/asibal/Documents/Resona Lab/` (match the folder name to the
  effect, e.g. `reverb2`, `JClones_*`; confirm with its `resona.project.json`) and work in
  that project — saying it is the ask to edit that sibling project.
- **"Add support to these effects":** when I say "add support to these effects", it means add
  them to RBOX95's compiled fallback catalog (used by firmware without `entry_pack_id`).

## Read first

- `docs/resona/box-apps.md`: how an app runs, the platform API by topic, the rules.
- `docs/resona/resona-box.md`: the device (screen, encoders, blocks, flash, limits).
- `docs/resona/tools.md`: every command, and the MCP tools if your client has them.
- `docs/resona/recipes.md`: worked changes (a new page, a setting, a MIDI mapping).
- The Resona SDK (= the pinned/resolved SDK, see *Local paths*) `include/resona/platform.h`: the exact API (read-only); use `resona-lab sdk status . --json` for its location. `ui.h` draws shapes and text,
  `libc.h` lists the few C functions an app has.

## The project

- `resona.project.json`: name, id, version, `"kind": "app"`, sources (- `src/factory.c`
- `src/renderer.c`).
- C and C++17 sources, built for the Resona device runtime into `build/<id>.rpk`.
- `build/` is output; never edit it.
- The standalone web page in `web/` (`web/index.html`, hosted via GitHub Pages) is
  referred to as the **Web Manager**. Its functionality has been moved into the web editor
  (`editor/`, bottom Manager section); the standalone page is kept for legacy purposes only
  and should no longer be updated, apart from automatically redirecting to the
  official editor URL.
- Keep the **web editor** (`editor/`) in sync automatically: when a Box-side change affects
  behavior or protocol the editor mirrors (including its `?demo=1` fake), update `editor/`
  in the same change without waiting to be asked.
- Do not automatically edit the **"Open this page in Chrome or Edge..."** help paragraph in
  the web editor (`editor/index.html`); the user edits that text manually.

## Preset export contract

The exported preset JSON (**Export Preset** / **Export All Presets (zip)**, consumed by
**Import Preset**) is the durable, user-owned backup format and the source of truth for
keeping presets across app updates and internal storage changes. It outranks the device's
internal record format (`RCS2` in `PRESET-FORMAT.md`), which is an implementation detail.

- Keep the JSON human-readable, simple, and consistent with the existing format
  (`"format": "RBOX95 Preset"`, `version` 2; one preset per file). The exported file must
  identify its data-structure format/version (and may include the Box/app version). Do not
  expose raw internal storage records or storage-layout details.
- This is different from the Device Manager's raw backup/restore, which is generally only
  compatible with the Box/app version that exported it. Preset export files are portable and
  self-describing, but importing is not guaranteed to work on every Box/app version (for
  example, effects, models, or newer features may be unavailable). Do not block import solely
  because of a Box/app version mismatch: attempt a best-effort import and report anything that
  was skipped or unsupported.
- Previously exported files must stay importable across future app versions and internal
  record changes. Prefer additive, optional fields and tolerant import (ignore unknown
  fields; apply sensible defaults when optional data is absent).
- Never silently break compatibility with an existing exported preset file. Any deliberately
  incompatible change must be explicitly requested by the user and documented.
- Changes to export/import or internal preset storage must keep both working together and
  preserve backward-compatible import; update the relevant tests and docs (`manual.md`,
  and `PRESET-FORMAT.md` when the device record changes).

## Preset migration and released baseline

- **Current released build reference:** RBOX95 **0.2.156** (Platform firmware **1.06**),
  preset format: **RCS1 version 2**. The current development build uses `RCS2` version 4;
  boot migration converts released `RCS1` v2 presets directly to `RCS2` v4 (intermediate
  unreleased versions are disregarded).
- **On device boot, scan all presets. If an old version of the preset structure is found,
  immediately migrate it to the new version and save it, then show a toast message:
  "Presets migrated". If any issue is encountered, ignore it and do not save that preset.**
  Migration must never prevent the device from being used, crash, or force an automatic
  reboot.
- Keep the preset migration code separate and easy to remove in future updates (duplicated
  old parser/directory reader in `src/preset_migrate.c` / `src/preset_migrate.h`, with only
  small marked hooks in `src/chain.c` and one source entry in `resona.project.json`). Code
  duplication inside the migration module is acceptable if it reduces removal risk.
- Migration must not consume CPU/memory resources when not in use: run only during initial
  bootup, allocate temporary buffers only when old presets are actually found, and free all
  temporary memory when its job is done.
- **This is the default behavior on future updates that change the app store data structure
  in a non-backward-compatible way.**

## The loop

```sh
LAB="/Applications/ResonaLab.app/Contents/MacOS/resona-lab"   # bare `resona-lab` is not on PATH here
$LAB app build .        # compile and link for the box (--json for machine output)
$LAB app install .      # build and install on a connected box; it reboots into the app
$LAB app info           # what the box runs now (the app, or safe mode and why)
$LAB app reboot --safe  # one boot in the platform's safe-mode UI
```

Preview the whole UI with `resona-lab app preview`, and build often (the compiler
catches most mistakes). Validate device-dependent behavior on a box.

**Auto-install on a connected box:** after every successful build, check whether a box is
connected (`resona-lab app info`). If one is, install the latest build automatically — run
`resona-lab app install .` without asking first (it rebuilds the current tree and reboots into
the app), so the box always runs the latest build. If no box is connected, skip installing and
say so in your summary. If the build or install fails, report the error instead of retrying.
If the box comes up in safe mode after an install, your app crashed while starting: read
`app info`, fix, and install again (installing always works in safe mode).

**Web-only changes need no firmware build or install:** if a change touches only the web
editor (`editor/`) or the Web Manager (`web/`) — no Box-side (`src/`) code — do **not** run
`resona-lab app build` or `resona-lab app install`, even when a box is connected, and do not
let the auto-install rule above trigger one. Web-only changes do not affect the app/firmware
on the box and ship with the web page itself (e.g. GitHub Pages); verify them in the browser
instead (e.g. the `?demo=1` fake). The build/install loop applies only when Box-side code
changes.

**Whenever the web editor is updated, automatically run the
`/Users/asibal/Documents/Resona Lab/editor_cloudflare.sh` shell script (in the parent Resona
Lab folder, not in this repo) and don't wait for it to finish.** Run it in the
background (fire-and-forget) so the update is deployed to the Cloudflare DEV URL
without blocking the task.

**Deploying the web editor — Cloudflare for development, GitHub Pages for
production:** the canonical production web-editor PWA is the GitHub Pages URL
`https://asibal.github.io/rbox95/editor/` (the repo manifest's `id`,
`start_url`, and `scope` are absolute there). During development, deploy to
Cloudflare Workers Static Assets for testing; use GitHub Pages only for a
production release. The standalone `web/` page is legacy and is not updated by
an editor deploy (see *The project*), apart from its existing redirect to the
production editor URL. No firmware build/install is involved (see *Web-only
changes* above).

**Development — Cloudflare:** when the user says "deploy the web editor to
cloudflare pages" or "deploy the web editor to my cloudflare" (or otherwise
asks to deploy to Cloudflare/workers.dev), deploy as one **Worker with Static
Assets** (`wrangler deploy`) — not a Cloudflare Pages project (Cloudflare
steers new static sites to Workers). Deploy the current working tree as-is;
do not commit or push unless asked. **Always update the PWA settings to
reflect the Cloudflare URL in the staged copy, but do not reflect those changes
in the repo — this is the dev version of the web editor. Also append "(DEV)"
to the PWA application name in the staged copy so it is installed as
"RBOX95 Editor (DEV)" (set manifest `name` and `short_name` to
"RBOX95 Editor (DEV)"); never change this in the repo.**

1. **Stage:** copy `editor/` into a staging `public/editor/` directory (a temp
   dir is fine; recreate it from the repo if it is gone). Add `web/` only if the
   user asks to test the full production root layout — its redirect stub points
   at the production GitHub editor, so `/web/` on workers.dev will bounce to
   production. Use a minimal assets-only `wrangler.jsonc`:
   `"name": "rbox95"`, `"compatibility_date"` = today, and
   `"assets": { "directory": "./public" }` — no `main`, no `binding`.
   **Staged-manifest override (dev only):** in the staged copy only, rewrite
   `start_url`/`scope` to the workers.dev editor URL and set the manifest `id`
   to a dev-specific identifier on that origin (e.g.
   `https://rbox95.<account-subdomain>.workers.dev/editor/dev/`), distinct from
   the production GitHub Pages `id`, so Chrome treats the GitHub Pages prod PWA
   and the Cloudflare dev PWA as separate installable apps. Set `name` and
   `short_name` to `RBOX95 Editor (DEV)` as noted above. If the staged PWA
   settings change, also change the cache name in the staged `sw.js` (e.g.
   `v8-dev`) so an already-installed dev PWA updates its cached manifest; never
   change the repo manifest or repo `sw.js` for this.
2. **Auth:** run `npx wrangler whoami` first. If not logged in, run
   `npx wrangler login --scopes account:read --scopes user:read --scopes workers_scripts:write`
   (one `--scopes` flag per scope; a quoted space-separated string is invalid)
   and let the user approve in the browser. Never use the default full scope
   bundle — in particular never grant `billing:write`. Add
   `--scopes workers_routes:write --scopes zone:read` only when attaching a
   custom domain/route. Tokens stay in Wrangler's config on this Mac; never put
   credentials in chat or the repo.
3. **Deploy:** `npx wrangler deploy` from the staging dir (permanent, on the
   user's account). Only if the user asks for a throwaway test URL, use
   `npx wrangler deploy --temporary` instead (temporary account; the deployment
   expires after 60 minutes unless claimed via the printed claim URL).
4. **URL:** `https://rbox95.<account-subdomain>.workers.dev/editor/`. A
   first-ever deploy auto-registers the workers.dev subdomain from the staging
   dir name, and DNS/certificate propagation can take a few minutes (TLS
   handshake failures until then are normal — retry).
5. **Verify live before reporting success:** every asset returns 200 (manifests
   as `application/manifest+json`), and in Chrome the service worker registers
   with scope `https://rbox95.<account-subdomain>.workers.dev/editor/`,
   precaches the shell, launches offline, and meets installability
   (`beforeinstallprompt` fires). Report it as the development/testing URL, not
   production.

**Production — GitHub Pages:** only when the user asks for a production
release/deploy to GitHub Pages:

1. **Prepare:** make the intended `editor/` changes in the working tree
   (including the usual version bump + a **Changes** line in `manual.md`
   when the change ships). Check `git status` and do not
   sweep unrelated changes into the deploy commit without flagging them.
2. **Deploy:** commit the intended changes and push the Pages source branch
   (`main`) to `origin`; GitHub Pages then rebuilds from the repo root.
   (Merely updating the PWA files locally, without a production-deploy request,
   is not a push.)
3. **Verify live before reporting success:** wait for the Pages build if needed
   (the live URL can lag the push), then confirm
   `https://asibal.github.io/rbox95/editor/`, its `manifest.webmanifest`
   (200, `application/manifest+json`, absolute official `id`/`start_url`/`scope`),
   `sw.js`, and icons all serve correctly, and in Chrome the service worker
   registers with scope `https://asibal.github.io/rbox95/editor/`, precaches the
   shell, launches offline, and meets installability (`beforeinstallprompt`
   fires). Bump the `CACHE` name in `editor/sw.js` whenever the cached shell
   (page/manifest/icons) changes, so installed apps refresh it.
4. **Report** the official URL as the production install address, and note an
   installed PWA is per-origin (a github.io production install is separate from
   any workers.dev development install).

## Testing the editor protocol directly (CoreMIDI probe)

The `resona-lab presets` commands cannot drive rbox95's web-editor protocol: they talk to the
platform preset bank (reserved SysEx), which is suspended while this app owns the graph and never
reaches `wx_handle`. To exercise the real editor protocol (`F0 7D 42 33 ...`) against a connected
Box from a shell, use the committed probe in `tools/editor-protocol-probe/` (single-file Swift +
CoreMIDI; no Python MIDI library exists on this machine — a ctypes/CoreMIDI attempt crashed with
SIGTRAP, do not retry that path):

```sh
swiftc -O -o /tmp/wxprobe tools/editor-protocol-probe/main.swift
/tmp/wxprobe info        # read-only: HELLO, GET_CHAIN, GET_PRESETS, GET_PACKS
/tmp/wxprobe load 11     # PATCH 12 (slots are 0-based in the protocol)
/tmp/wxprobe add 3 4     # ADD_PACK catalog 3 at pos 4; poll chain 250ms x16 (watch FAULT)
/tmp/wxprobe addq 8 6    # add once, print chain (quick status checks)
/tmp/wxprobe cpu         # last device-recorded CPU % + cpu_max flag (read-only)
/tmp/wxprobe poll 12     # read-only fault watching
```

Reply `STATUS` bytes: `0` OK, `1` ARG, `2` CONFIRM, `3` FAILED, `4` NO_MEM, `5` CPU,
`6` FULL (4–6 only from builds >= 0.2.102; older firmware replies `3`).

**CoreMIDI lessons (already solved in the probe — don't rediscover them):**

- The Box appears as one source and one destination, both named "Resona Box": send via
  `MIDISend` to the *destination*, receive by connecting the input port to the *source*,
  selecting endpoints whose display name contains "resona".
- Input callbacks are delivered on the main run loop: dispatch the scenario on a global
  queue and keep the main thread in `CFRunLoopRun()` (the scenario `exit()`s when done).
- **Long replies arrive split across multiple `MIDIPacket`s** (packet data <= 256 bytes;
  a `GET_CHAIN` reply can exceed that). Reassemble bytes until the buffer starts with `F0`
  and ends with `F7` before matching cmd/seq — the editor's JS client does the same. If
  HELLO replies but `GET_CHAIN` times out, suspect reassembly, not the transport.
- On this SDK/Swift, `MIDIPacketList`'s first packet is at **offset 4** (not 8),
  `MIDIPacket.size` is 268, `data` is at offset 10 and `length` is `UInt16`. The probe uses
  `MemoryLayout` offsets instead of hard-coding; assuming 8 silently sends garbage (send
  returns `noErr`, nothing reaches the Box).
- Swift details: call `assumingMemoryBound` on an `UnsafeMutableRawPointer` (not a buffer
  pointer element), and match pending requests with an incrementing waiter ID — closures
  have no identity to compare with `===`.
- Integers are five 7-bit little-endian groups (`u32`/`i32`), strings are u8-length +
  ASCII, and `GET_CHAIN` has two trailing scene bytes on scene-aware builds (absent on
  older ones). Pack indexes are the `GET_PACKS` catalog indexes (five factory engines
  first, then packs); add positions must be `<=` the current effect count (append = count),
  otherwise the reply is `ARG` with **no payload** (failure replies from a performed add
  still carry the count byte).
- Shell gotcha (zsh): unquoted `$spec` does not word-split. Pass arguments explicitly
  (`./wxprobe addq 3 4`), never via a `"3 4"` loop variable.

**Behaviour lessons from device testing (preset 12, firmware 1.06):**

- A graph commit is **not** CPU-benchmarked: an over-budget add replies OK, and the CPU
  guard faults the most expensive effect **~0.25–0.75 s later** (the Box refreshes fault
  every 500 ms). When device-testing, judge adds by polling `GET_CHAIN` for a couple of
  seconds after add/model/enable, never by the immediate reply or first chain read. (The web
  editor itself no longer infers overload from the fault flag — the device records CPU
  before each add and 1 s after each add/remove and sets cpu_max on a >10-point drop; the
  editor only reads that recorded result back 1.5 s after its add/remove.)
- NO_MEMORY is usually fast-RAM **contiguity**, not the free total: `chain status` can show
  >150 KiB fast-free yet `effect_create` refuses with "No sufficiently large contiguous
  allocation". Reloading the preset resets allocations/fragmentation. NAM and the reverbs
  are the big fast-RAM users; e.g. preset 12 + NAM (still fits) + sdk reverb leaves too
  little contiguous fast RAM for Micro Reverb.
- `resona-lab chain status` is a useful corroboration (CPU %, fast/PSRAM/code free,
  rejection text) alongside the probe.

**Safe device-test workflow:**

1. `$LAB app info` (confirm the Box/app), then probe `info` **read-only** and record the
   active slot and `dirty` flag. Loading a test preset discards unsaved tweaks — say so in
   your summary if it was dirty.
2. Load only the preset the user named (0-based slot), mutate the **live** chain only.
   The probe deliberately has no save command; never `SAVE_PRESET` into a test slot unless
   the user explicitly asks.
3. Afterwards reload the test slot to prove its stored chain is untouched, then load the
   originally active slot and verify its headers/dirty state match step 1.

## Hard rules (short version)

- `init`, `event` and `frame` run on the app's main thread and must return quickly; never
  wait in them. Use `timer_start` for periodic work. Background threads and RTOS mutexes are
  unsupported in the protected runtime; keep work bounded and event-driven.
- Draw into the back buffer from `screen_begin`, then `screen_present` the changed rectangle.
- Use `P->alloc` (counted against `heap_bytes` in your `resona_app`), not `malloc`; the app
  links no C library beyond `resona/libc.h`.
- Check every platform return value (`RESONA_OK` or a negative `RESONA_ERR_*`).
- Reserved SysEx ops belong to the platform; you cannot send or receive them.

## README.md is the public page

`README.md` is uploaded with every release and shown as this project's page in Creator Lab.
Write it for players, not developers; developer notes go in `DEVELOPING.md`.

- **`README.md` is editable only by the user. AI agents must never edit `README.md`** — not
  even to document a new feature, fix a typo, or update controls; if a user-facing note
  belongs in `README.md`, raise it in your summary instead of editing it.
- The auto-generated manual (`## Complete Manual`) and the `## Changes` changelog live in
  `manual.md`, which AI agents own and update.
- When you add, remove or rename a parameter or control, or change what it does, update the
  **How to use it** and **Controls** sections of `manual.md` in the same change.
- Add a line under **Changes** in `manual.md` for each new version (match the version in
  `resona.project.json`).
- **Increment the version in `resona.project.json` on every change** (patch-level, e.g.
  `0.2.1` → `0.2.2`, unless the change is a release-worthy minor/major bump). The Settings
  **BOX VERSION** row displays `RESONA_APP_VERSION`, which the build injects from that file,
  so the screen always shows the version that is actually running — never hardcode a version
  string in `src/`.
- Images go in `images/` and are linked with a Markdown image link to a relative path such as `images/screen.png`
- `images/cover.png` (or `.jpg`/`.webp`) is the cover shown on the project card and page; Upload sends it
  (PNG, JPEG, WebP or GIF, at most 8 MB each, up to 20). They are uploaded with the README.
- Keep it honest: describe only what the code does. No external image links; they are not shown.

## Do not

- Edit cached/bundled SDK files or `docs/resona/`. Use an explicit `resona-lab sdk sync .` to update this project; other projects keep their pins.
- Commit `build/`.
- Clear a box's data unless the user asks. Installing the latest build on a connected box is
  automatic for Box-side changes (see *The loop*) — do not ask first, and do not skip it when a
  box is connected. Exception: web-only changes (`editor/`, `web/`) never trigger a build or
  install (see *Web-only changes* under *The loop*).
