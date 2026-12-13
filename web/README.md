# Web Manager (`web/index.html`)

A minimal page for teaching the box new effect IDs (up to 20, persisted in the
box's app store): pick the effect's `.rpk` file and the ID (and display name) are
read from the pack's META section automatically, or type an ID by hand; then pick
the matching unresolved effect and save. Also Backup/Import of the box's whole app
storage (all 12 presets, settings and saved IDs) to/from a JSON file. It talks to
rbox95 over USB MIDI or Bluetooth LE (Chrome/Android, HTTPS page) using the same
WX protocol as `editor/index.html`, but with plain controls only.

## Hosting on GitHub Pages

1. Push this repository to GitHub.
2. In the repo settings: **Pages → Build and deployment → Deploy from a branch**,
   source = your branch, folder = `/ (root)`.
3. Open `https://<you>.github.io/rbox95/web/` in Chrome or Edge: on desktop use
   USB MIDI (Web MIDI needs a secure context and a USB MIDI device); on a phone
   choose **Bluetooth LE**, enable Bluetooth on the Box, and pick its MIDI device.

Append `?demo=1` to preview the page against a simulated box, no hardware needed.

The separate full editor stays at `editor/index.html` (serve that folder with
any static server, e.g. `python3 -m http.server` inside `editor/`).
