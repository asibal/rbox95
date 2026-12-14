# RBOX95 Controller

Creator Lab companion interfaces for RBOX95. `mobile/` is the touch controller:
the web editor's page sized for a phone (presets, scenes, every effect with its
parameters inline, add effect, and Device Manager for saved effect IDs plus
backup/restore). `web/` is the generic single-fader example interface.

The controller speaks RBOX95's own SysEx protocol (`F0 7D 42 33 ...`, the same
one the web editor uses). The implementation lives in `shared/`:

- `rbox95-protocol.js` - frame constants, 7-bit-safe `Writer`/`Reader` and the
  request/reply `Rbox95Client` (mirrors `wx_handle` in `src/chain.c` and the
  `Client` in `editor/index.html`).
- `rbox95-demo.js` - `DemoBox`, an in-memory RBOX95 for `?demo=1`.
- `rbox95-state.js` - device snapshots, display-unit conversion for factory
  effects and the action layer.

Keep the protocol module in sync with the Box-side protocol when it changes
(see `DEVELOPING.md`, *Web editor protocol*). BLE MIDI hosts cap one SysEx
message below 256 bytes, so the client requests small pages (3 parameters, 5
models, 6 packs, 2 saved IDs per reply) and advances by the rows it actually
received.

`shared/device.js` provides the MIDI transport (Web MIDI, or the companion
host's native MIDI) and verifies the target App identity/version before any App
message is sent. The host provides MIDI transport, never device-specific
application semantics. Preview uses `?demo=1` and no hardware.

Enable Web and/or Mobile in Creator Lab. Export writes a portable `.clcontrol`
file and/or a static website folder. The source App ID/version are bound
automatically by Creator Lab at build time.

Desktop browsers need Web MIDI support; mobile native USB support depends on the
companion host. BT packet framing is never implemented by controller authors.
Keep framework outputs and assets local. Do not embed credentials in
controllers.
