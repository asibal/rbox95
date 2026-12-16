# Web Manager (`web/index.html`)

A minimal page for teaching the box new effect IDs (up to 20, persisted in the
box's app store): pick the effect's `.rpk` file and the ID (and display name) are
read from the pack's META section automatically, or type an ID by hand; then pick
the matching unresolved effect and save. Also Backup/Import of the box's whole app
storage (all 12 presets, settings and saved IDs) to/from a JSON file, and Export/Import
of just the saved effects as a JSON list of `{"name","id"}` pairs in a text box
(duplicates are skipped; invalid JSON shows an error and imports nothing). It talks to
rbox95 over USB MIDI using the same
WX protocol as `editor/index.html`, but with plain controls only. Bluetooth LE is not supported.

## Hosting on GitHub Pages

1. Push this repository to GitHub.
2. In the repo settings: **Pages → Build and deployment → Deploy from a branch**,
   source = your branch, folder = `/ (root)`.
3. Open `https://<you>.github.io/rbox95/web/` in Chrome or Edge on a desktop with the
   Box plugged in over USB-C (Web MIDI needs a secure context and a USB MIDI device).

Append `?demo=1` to preview the page against a simulated box, no hardware needed.

## Installing as an app (PWA)

Both hosted pages are installable web apps. Open the page over HTTPS in Chrome
(desktop or Android) and choose **Install app** in the ⋮ menu — or tap the page's own
**Install app** button, which appears while Chrome offers the install. The installed
app launches full-screen from the home screen/dock, and its service worker
(`sw.js` in this folder) caches the page shell, so it opens offline too — the
`?demo=1` preview included.

Connecting to the Box works exactly as in a browser tab: Chrome or Edge over USB
MIDI. On Android, Chrome supports Web MIDI over USB — plug the Box in with a
data-capable USB-C cable (phone in USB-host/OTG mode), tap **Connect**, and allow
Chrome's MIDI permission prompt. (Neither page uses Bluetooth LE; the Box appears
as a USB MIDI device.)

Developer note: bump `CACHE` in `sw.js` (in both `web/` and `editor/`) whenever the
page or `sw.js` changes in a way installed apps must pick up at once. Navigations are
network-first, so launches while online always fetch the deployed page; the cache
only serves when offline.

The separate full editor stays at `editor/index.html` (serve that folder with
any static server, e.g. `python3 -m http.server` inside `editor/`).
