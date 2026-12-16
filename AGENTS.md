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
  and should no longer be updated.
- Keep the **web editor** (`editor/`) in sync automatically: when a Box-side change affects
  behavior or protocol the editor mirrors (including its `?demo=1` fake), update `editor/`
  in the same change without waiting to be asked.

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

**Deploying the web pages to Cloudflare:** when the user says "deploy the web
editor to cloudflare pages" (or otherwise asks to deploy the web pages to
Cloudflare), deploy **both** PWAs (`web/` and `editor/`) as one **Worker with
Static Assets** (`wrangler deploy`) — not a Cloudflare Pages project
(Cloudflare steers new static sites to Workers); deploy just one page only if
the user names it. Deploy the current working tree as-is; do not commit or push
unless asked. No firmware build/install is involved (see *Web-only changes*
above).

1. **Stage:** copy `web/` and `editor/` into a staging `public/` directory
   (a temp dir is fine; recreate it from the repo if it is gone, and drop
   `web/README.md` from the copy), with a minimal assets-only `wrangler.jsonc`:
   `"name": "rbox95"`, `"compatibility_date"` = today, and
   `"assets": { "directory": "./public" }` — no `main`, no `binding`.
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
4. **URL:** `https://rbox95.<account-subdomain>.workers.dev/web/` and `/editor/`.
   A first-ever deploy auto-registers the workers.dev subdomain from the
   staging dir name, and DNS/certificate propagation can take a few minutes
   (TLS handshake failures until then are normal — retry). Warn the user they
   can edit that subdomain in Dashboard → Workers & Pages → subdomain settings,
   and should do so **before** installing the PWAs (changing it changes the
   origin an installed PWA is tied to).
5. **Verify live before reporting success:** every asset returns 200 (manifests
   as `application/manifest+json`), and in Chrome both service workers register
   with scope `/web/` resp. `/editor/`, precache the shell, launch offline, and
   meet installability (`beforeinstallprompt` fires). Report the URLs and note
   an installed PWA is per-origin (a workers.dev install and a github.io
   install are separate).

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

- When you add, remove or rename a parameter or control, or change what it does, update the
  **How to use it** and **Controls** sections of `README.md` in the same change.
- Add a line under **Changes** for each new version (match the version in `resona.project.json`).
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
