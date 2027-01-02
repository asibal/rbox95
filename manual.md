## Complete Manual (everything below is auto generated)

RBOX95 is a customizable effect chain for the Resona Box. It starts empty: build your chain from
the five factory engines (**Gate, Comp, Resona, NAM, Cab** — each at most once) and installed
RPK effects, up to eight effects in total, turn individual effects off, rearrange the order,
and save the result to one of twelve preset slots.

The main page shows your chain as pedals, plus the header row: preset, scene, settings and
volume; **SAVE** sits at the bottom left as the last item in the cursor order, and the CPU
percentage is shown at the bottom right. Next to the preset number is a small **S** box that selects a **scene**, handled like
the preset header: focus it, click it, turn Encoder 1 to choose a scene, click again to apply
it. It reads just **S** while the preset has no S2–S5 scenes, and shows the scene number
once they exist. Each preset has up to five scenes (**S1**–**S5**): S1 is the preset as saved, and S2–S5 are
optional variants with the same effects in the same order but different parameter values and
on/off states — tweak parameters while a scene is active, then SAVE to store them in that scene.
While any scene S2–S5 exists — whether one is currently active, or the preset was saved
with scenes while S1 is active — the chain is locked (no adding, moving or removing effects;
the **+ ADD** tile is also hidden while S2–S5 is active). Trying to edit the chain anyway
— clicking **+ ADD**, or long-pressing a pedal to move or remove it — shows the message
*DELETE ALL SCENES TO EDIT THE CHAIN.* Deleting the last scene lifts the lock at once. Long-press the **S** box to open the Scenes screen:
**ADD SCENE** adds a new scene copying the current one and switches straight to it, back on
the main page; **DELETE SCENE** (shown only while S2–S5 is active) deletes the current scene,
switches back to S1 and returns to the main page.
In Settings, **ENC2 PRESS** can be set to **SCENE** so each Encoder 2 press steps straight to
the next scene. **ENC2 PRESS** and **ENC2 LONG** can also be set to **CC 127**, which triggers
whatever custom MIDI control is mapped to CC 127, alternating values 127 and 0 on each
trigger (starting with 127), without sending an actual MIDI message. Switching scenes discards unsaved changes (yellow dot) — press **SAVE**
before switching to store your tweaks in the scene you're leaving; scenes are stored with
the preset and saved with **SAVE**.
**Preset Settings** (Web Editor → **Preset Settings**, after **Add an effect**) are optional
key/value settings stored with the preset. The editor lists them with **Edit** and **Delete**
buttons and an **Add Preset Setting** button; the name is chosen from a predefined dropdown
(**Scene Fade Speed**, stored as `SCENE_FADE_SPEED`; **Parallel**, stored as `PARALLEL`; and
**Parallel Mix**, stored as `PARALLEL_MIX`) and the value is entered next to it, with
key-specific help and validation in the page. The **Scene Fade Speed** value is pre-filled with
1500 when its key is selected. The **SCENE_FADE_SPEED** key takes 0 or a whole number from 90 to 3000 (milliseconds):
when scenes are switched on a preset that has it, the changed parameter values fade smoothly
over that time instead of jumping; absent, 0 or a value below 90 keeps the normal instant switch. Switching scenes
again while a fade is running retargets from the current values, and changing the fade speed
while it runs retimes the remaining fade; editing a parameter or saving finishes the fade first.
The **PARALLEL** key takes a block number 1–7 (counting all blocks, including off ones): that
effect block and the next block run in parallel from the preceding signal, and their outputs
mix into the following effect block (or the chain output if they are last). Both blocks must be
on; an absent or invalid **PARALLEL** value, or either block being off, keeps the normal serial
chain. **PARALLEL_MIX** (1–100, optional) sets the mix percentage for the **PARALLEL** block;
the next block gets the rest, and absent/invalid defaults to 50/50. Mix gains apply to each
branch output. Parallel routing is read from the preset's settings when it loads (and active
preset settings saved in the editor rebuild the live graph immediately). The two blocks in the
active parallel pair show a white line in the upper part of their rectangles on the Box main
page and the label **PARALLEL** instead of **FACTORY**/**RPK** in the web editor.
The same key cannot be used twice on one preset. Settings are saved immediately on the box from
the editor and are included in preset export/import (importing a preset file with no settings
clears the overwritten preset's settings); only the web editor edits them.
Over MIDI (honouring the **MIDI CHANNEL** setting, 0 = OMNI): **CC20** = preset down,
**CC21** = preset up, **CC22** = scene down, **CC23** = scene up, **CC24** with value
0–4 selects S1–S5 directly, and **Program Change** 0–11 jumps straight to preset slots
1–12 — all with any value triggering.
Custom MIDI controls (Web Editor → Device Manager → **Custom Midi Control**) map a free MIDI CC
(0–127; CC20–24 stay reserved) to one parameter of an effect in the current chain, up to 20
entries. Each entry picks a target effect and parameter, a translation mode, and a preset
number (0 = all presets, 1–12 = that preset only). The first target-parameter option on every
effect is **Toggle Effect**: CC value 0 turns the effect off, and 1 or greater turns it on.
**Direct** uses the CC value as the exact parameter value (for RPK parameters whose range fits
0–127, e.g. CC 60 sets Mix to 60 %); **Normalized** spreads CC 0–127 across the whole parameter
range (factory-engine parameters always use Normalized). Value translation defaults to
**Normalized** when choosing a new target. The target effect list only shows effects used in the
current preset. Targets match the first occurrence of that effect type in the active preset's
chain; entries are stored on the box, survive reboots, and are included in Device Manager
backup/restore.

- **Turn the left encoder** to move across the header and pedals.
- **Click a pedal** to open its editor. There you can turn it on or off, switch models (Resona,
  NAM and Cab), switch the Gate between Gate and Auto Gate, and adjust its parameters. Model
  and Gate-type names scroll as you turn; the sound switches once the knob rests (or when you
  leave the editor), so spinning through models stays smooth.
- **Move pedals** (when no S2–S5 scenes exist; while scenes exist the chain is locked — see
  above): long-press a pedal, turn to move it, click to finish. While moving, long-press
  again to remove that effect.
- **Add an effect**: turn all the way to the **+ ADD** tile at the end of the chain and click it.
  On the ADD EFFECT page:
  - **EFFECT** — click to open the list of the five factory engines (one already in the chain
    shows **IN CHAIN** and cannot be added again) and the installed RPK effects, and pick one.
    For the bundled Micro effects, an older duplicate is removed automatically on startup or
    catalog refresh once the current bundled version is installed, leaving one clean entry.
    If a bundled duplicate cannot be removed yet (for example while still in the live chain),
    it is shown as **EFFECT NAME (OLD)**, cannot be added, and shows **OLD VERSION** if tried.
    Third-party duplicate effects are left as ordinary entries (the Box firmware cannot
    disambiguate same-ID third-party copies without version/CRC metadata). Presets use the
    newest installed version when it can be identified (App-owned/bundled effects are matched
    by their current version; for third-party duplicates sharing an ID the Box firmware must
    resolve the newest copy);
  - **ADD EFFECT** — append the effect at the end of the chain (move it afterwards with the
    long-press gesture if you want it elsewhere).
- **Save**: click **SAVE** at the bottom left or double-click the left encoder. A small yellow dot next to the preset number means the chain
  has unsaved changes. Pressing **SAVE** when there are no unsaved changes shows **SAVED. UNCHANGED**. Saving over a slot that already holds a preset asks you to confirm: the
  tile then reads **SAVE?**; click again to overwrite.
- **Save As**: long-press **SAVE** — the tile then shows the current preset number instead of
  "SAVE". Turn the left encoder to choose another preset number, then click to save the chain
  into that slot (replacing whatever was there) and make it the active preset. Long-press
  again (back/home) cancels.
- **Load a preset**: click the preset header, turn to a slot (PATCH 1–12; preset 1 shows
  **RBOX** until it has a name), click to load. Loading
  replaces unsaved changes. Clicking an *empty* slot instead makes it the active slot with the
  current chain unsaved in it, so you can SAVE into any slot; the yellow dot means unsaved.
- **Right encoder (Encoder 2)**: turn it to adjust the parameter mapped to it — long-press a
  parameter in its editor, or a Global EQ row, to map it (long-press again to unmap). When
  nothing is mapped, turning Encoder 2 adjusts the master volume instead; inside an effect
  editor it always adjusts the master volume (Encoder 1 edits the parameters there). Clicking
  it steps to the next preset — on press-down by default, because **ENC2 LONG** defaults to
  **NONE** in Settings (assign it an action there to go back to acting on release).
- **Web editor**: (EXPERIMENTAL) the project includes `editor/index.html`, a single-page browser editor for
  everything above. The editor uses the bundled Google Sans Code font, cached with the installed app
  for offline use. Plug the Box in over USB-C, open the page in Chrome or Edge (browsers only
  allow MIDI/Bluetooth on secure pages, so serve the folder with any static server such as
  `python3 -m http.server`, or open it over https), press **Connect**, and every effect's
  parameters, on/off, model and order, and the twelve preset slots are on one page. Choose
  **Bluetooth LE** under **Connection** instead of **USB MIDI** to connect wirelessly (make sure
  Bluetooth is enabled on the Box in Settings and pick its MIDI device, not its Audio device; on
  a phone use Chrome on Android over HTTPS). Changes are
  live as you move them; use a slot's **Save** to store them. The **Rename** button next to the
  preset dropdown renames the selected preset on the Box (web only, up to 8 characters; invalid
  characters are removed and longer text is truncated before saving), and
  **Save As** asks for a preset number and stores the playing chain in that slot. The **More..**
  button after **Save As** reveals **Export Preset**, **Import Preset** and **Export All Presets
  (zip)**: Export downloads the current preset as readable JSON (base chain plus changed effect
  blocks for each scene), and Export All (zip) asks for confirmation, switches through the saved
  presets, downloads each in the same JSON format as individual files inside one zip, skips any
  preset that fails (reporting which ones), and returns to the original preset; Import recreates
  the chain and scenes step by step and saves the current preset automatically
  (installed effects and models must be present on the Box). If an effect cannot be found, Import
  skips it, continues with the remaining effects, and reports the missing effects in one alert;
  when any effect is missing, scenes and Preset Settings are not imported. Device Settings and Global EQ are
  currently not supported in the web editor — use the Box's own Settings page for those.
  Below the preset slots, a **Scenes** row switches between S1–S5 and can add a scene (a copy
  of the current one), duplicate the current scene (on S2–S5), or delete the current scene
  — the same rules as on the Box, including saving unsaved changes first when switching.
  The Device Manager also has a **Batch Import/Export Effect IDs** button that opens its
  bulk JSON import/export section, and holds **Custom Midi Control** entries (add/delete
  only, up to 20), which map MIDI CCs to effect parameters; see the MIDI paragraph above.
  **Touch Control Settings** is the last section of the Device Manager, including the
  loading emoji character, font size, fade speed, starting opacity, and a button to preview
  the loading emoji. It also has color pickers for **Accent color** (swipe value popups, active
  FX header highlight and the Connect button), **Top bar background color**, **Page
  background color** and **Top bar controls background color** (the Preset dropdown, Scene
  dropdown and Save button together), listing every color from the Computer Hope HTML color
  table. The three top bar controls always share the same height, use a 2px LightGray border
  with 9px padding, and have no focus border/outline. FX block sections use the page
  background color.
  Add `?demo=1` to the page address to preview it against a simulated Box, no hardware needed.
  For effects the box cannot yet identify, the separate page in `web/` (`web/index.html`,
  also hostable via GitHub Pages — see `web/README.md`) reads an effect's ID from its
  `.rpk` file (or lets you type it in) and saves it on the box: up to 20, saved across
  reboots — so a newly installed effect can be added without an app update. Both pages
  can be installed from Chrome (desktop or Android) via the ⋮ menu → **Install app** —
  an **Install app** button on each page appears while Chrome offers the install — and
  then launch offline from the home screen/dock (see **Changes** for 0.2.101).
  (The LIVTRA Resona Box Web Editor at livtramusic.com edits the factory preset bank, not this
  app: it cannot see RBOX95's chain or its twelve slots, so use this page instead.)
- If a preset is saved with an effect that is later uninstalled, its tile shows **?** (its editor still shows **MISSING RPK**)
  and the rest of the chain still plays. Reinstall the effect and the chain picks it up again;
  you can also remove the tile by long-pressing it twice on the main page.

Settings (Global EQ, loopback, Bluetooth/USB volumes, input gain, MIDI channel, and the
Encoder 2 actions) work as on the factory screen. Settings also holds **SOLO EFFECT**:
click it and pick any factory engine or installed RPK effect to run that single effect on
its own — the rest of your chain is unloaded (freeing CPU and memory) and nothing is
created or used until you pick, so SOLO EFFECT costs nothing at rest. A factory engine
runs in its editor (long-press Encoder 1 to go back). An RPK effect — for example the
**Tuner** RPK (`org.example.tuner1`), which needs to be installed — instead reboots the
Box into that effect alone, exactly as on the factory screen: the effect shows its own
screen and both encoders belong to it. Long-press Encoder 1 to reboot back into RBOX95;
your saved preset reloads as it stands — unsaved changes made before going solo are
discarded, so press **SAVE** first if you want to keep them. USB OUT and MUTE MODE do not apply while a solo effect is running. Settings also
holds **RELOAD EFFECTS**
(recreates every effect with its current settings — use this if an effect has been disabled by
CPU overload, the red marker on its tile) and **RESTART DEVICE** (click twice to confirm); these
two are the last standard rows, after the read-only **BLE MIDI** row. The other read-only rows near the
end are **FIRMWARE** (the platform version), **BOX VERSION** (this app's version) and
**FS/PS RAM** (`99% 99%`) — a snapshot of the chain's current FastRAM and PSRAM usage taken when
Settings is opened: the first percentage is the used share of the FastRAM heap and the second
the used share of the PSRAM heap. It is not updated while Settings stays open; leave and reopen
Settings to refresh it. The read-only **BLE MIDI** row
shows the Bluetooth MIDI device as far as the box can tell: `NONE` until a Bluetooth MIDI
device sends something, then `SEEN CH<n>` with the last channel heard (the platform exposes
no peer identity, and typical BLE MIDI devices do not answer identity inquiries).

- **Recording to a computer/DAW over USB**: set **USB OUT** in Settings (click the row, then
  turn Encoder 1; clockwise = **WET+DRY**, anticlockwise = **WET ONLY**). **WET+DRY** (the
  default) splits the USB output for reamping — channel 1 is the wet chain signal tapped
  directly at the chain output (guitar only, with no USB/Bluetooth monitoring or loopback
  mixed in, and before Global EQ), channel 2 is the dry guitar input. **WET ONLY** sends the
  device mix (post-EQ, including any USB monitoring) on both channels, as on the factory
  screen. In bypass, both channels are dry either way. Record both and reamp the dry track
  in your DAW while keeping the wet take for reference.
- **Monitoring DAW effects (VSTs)**: turn **MUTE MODE** in Settings **ON** (with USB OUT =
  WET+DRY). The box chain's wet signal is then muted at the device output, while the dry
  guitar still goes to the DAW on USB channel 2 (and the wet chain is still captured on
  channel 1) and audio returning from the DAW over USB is still heard at the output — so you
  hear only your DAW/VST processing, and can test and monitor plugins from the DAW through
  the box. With USB OUT = WET ONLY, muting wet also removes the guitar from the capture (the
  capture is then the USB/Bluetooth monitoring mix only). MUTE MODE is not saved: it always
  starts **OFF** again after the box restarts.

## Controls

| Control | Action |
| --- | --- |
| Encoder 1 turn | Move selection; while editing, change the value |
| Encoder 1 click | Open / confirm / start editing |
| Encoder 1 double-click | Save the current preset (except on the ADD EFFECT pages) |
| Encoder 1 long-press | Back / home; on a main-page pedal, start moving it; on **SAVE**, start Save As (turn to pick the preset number, click to save there) |
| Encoder 2 turn | Adjust the mapped parameter; when nothing is mapped, the master volume. Inside an effect editor, always the master volume |
| Encoder 2 click / long-press | The actions chosen in Settings (by default: next preset on press-down / none; or step to the next scene if **ENC2 PRESS** is set to **SCENE**; **CC 127** triggers the custom MIDI control mapped to CC 127, alternating values 127 and 0) |
| Encoder 2 long-press on a parameter | Map Encoder 2 to that parameter; long-press again to unmap |
| Solo effect editor (factory engine): Encoder 1 long-press | Back to Settings; the effect chain reloads as it was |
| Solo effect screen (RPK): both encoders | Belong to the effect (its own screen) |
| Solo effect screen (RPK): Encoder 1 long-press | Reboot back to RBOX95; the saved preset reloads (unsaved changes are discarded) |
| Custom MIDI CC | Set the mapped parameter from the Web Editor Device Manager (CC20–24 stay reserved for preset/scene control) |

To free up the chain, turn effects off from their editor (**STATE**). Bypass (Encoder 2 action)
plays the guitar dry around the whole chain.

## Notes

- The chain holds up to 8 effects, built from the 5 factory engines (each at most once) and
  installed RPK effects.
- The ADD EFFECT picker lists the factory engines first, then every installed RPK effect on
  current firmware. On older firmware some packs may show as `ID ?` and cannot be added until
  the firmware is updated. Older installed copies of the bundled Micro effects are deleted
  automatically on startup or catalog refresh when a newer bundled version is present; if an
  old bundled copy remains temporarily (for example because it is in the live chain), it shows
  as **EFFECT NAME (OLD)**, cannot be added, and can still be auditioned with Settings > SOLO
  EFFECT. Third-party duplicate effects are not marked old and are left as ordinary entries;
  whether a same-ID third-party duplicate can be added or loaded depends on the Box firmware
  (removing the old copy is the safest workaround).
- The desktop preview has no audio and cannot add RPK effects; everything else can be tried there.

## Changes

### 1.0.138

- Settings: the **CPU/MEM** row is now **FS/PS RAM**, showing the percentage used of the
  FastRAM and PSRAM heaps (`99% 99%`, FastRAM first). CPU is no longer shown in Settings.

### 1.0.137

- Main screen: effect tile text left inset changed from 3 px to 4 px.

### 1.0.136

- Main screen: a missing RPK effect tile shows **?**.

### 1.0.135

- Version bump (no functional changes).

### 1.0.134

- Support for the **AC Sim** (`org.vard.ac-sim`), **Gramophone** (`org.example.gramophone`)
  and **GramophonePlus** (`org.example.gramophoneplus`) RPK effects: they can now be added
  from the ADD EFFECT page and from the web editor once the pack is installed on the box.

### 1.0.133

- Main screen: removed the **EMPTY CHAIN** message when the chain is empty.

### 1.0.132

- Web editor (Editor 1.0.42): cache bumped for the updated help text; updated stale ADD-tile
  code comment.

### 1.0.131

- Main screen: added another 3 px gap after **CPU** in the CPU readout.

### 1.0.130

- Main screen: the **%** sign in the CPU readout is scale 1, with more space between
  **CPU** and the digits.

### 1.0.129

- Main screen: the CPU readout shows small scale-1 **CPU** directly followed by the scale-2
  percentage (e.g. **CPU99%**), fitting within one effect-tile width.

### 1.0.128

- Main screen: the bottom-right CPU readout label is shortened to **C:** (e.g. **C:99%**).

### 1.0.127

- Toast messages now always use white text and a white left border.

### 1.0.126

- Main screen: the selected **SAVE** container has a rounded top-right corner matching an
  effect tile.

### 1.0.125

- Main screen: the selected **SAVE** container extends to the bottom edge and its text is
  vertically centred.

### 1.0.124

- Main screen: the selected **SAVE** button is cyan with black text, inside a container the
  width of an effect tile (72 px) flush with the left screen edge.

### 1.0.123

- Main screen: reverted the inside white/3 px underline to the previous cyan line indicator
  below the selected tile.

### 1.0.122

- Main screen: the inner selection underline is 3 px thick, left-aligned with the tile text
  inset (same for the **+** ADD button).

### 1.0.121

- Main screen: the selected effect tile inner underline is 2 px thick and 80% of the tile
  width; the selected **+** (ADD) button shows the same inner white underline.

### 1.0.120

- Main screen: the selected effect tile shows a white underline inside the tile below the
  text (90% of the tile width, centred) instead of the cyan line outside the tile.

### 1.0.119

- Main screen: empty placeholder slots are **#333333**; the **+** (ADD) button is **#555555**
  with no border.

### 1.0.118

- Main screen: empty placeholder slots are solid **#555555** without a border; the **+**
  (ADD) button has a **#BBBBBB** background.

### 1.0.117

- The no-changes save toast now reads **SAVED. UNCHANGED**.

### 1.0.116

- Pressing **SAVE** with no unsaved changes still re-saves the preset as before; only the
  toast message changes to **UNCHANGED**.

### 1.0.115

- Main screen: pressing **SAVE** (or double-clicking the left encoder) when the preset has no
  unsaved changes shows the toast **UNCHANGED**.

### 1.0.114

- Main screen: reverted the scene box to read just **S** when no extra scene exists yet.

### 1.0.113

- Main screen: the scene box reads **S+** when no extra scene exists yet.

### 1.0.112

- Main screen: swapped the positions of the volume and settings header buttons (cursor order
  follows the visual left-to-right order).

### 1.0.111

- Main screen: effect tiles are always left-aligned in the 2x4 grid, and unused slots show
  non-selectable empty placeholder boxes (dashed like the ADD tile, without the **+**).

### 1.0.110

- Main screen: the selected **SAVE** button shows a full rectangular highlight background
  (no left cursor line), matching the preset item’s selection style.

### 1.0.109

- Preset rename limit (8 characters) now synced to the mobile controller and shared demo fake;
  the Box header fits an 8-character name on slots 10–12 too, and the **SAVE?** label fits
  its highlight box.

### 1.0.108

- Main screen: the **SAVE** button no longer shows the left cursor line when selected.

### 1.0.107

- Main screen: the **SAVE** button is hidden while reordering effect tiles.

### 1.0.106

- Main screen: the preset name item starts at the left edge of the screen.

### 1.0.105

- Main screen: the preset header box is wider, fitting one more character (10 characters of
  "<number> <name>" at scale 3; the scene/volume/settings boxes stay right-aligned).

### 1.0.104

- Preset name limit raised from 5 to 8 characters (Box rename handler, Web Editor 1.0.41
  rename input and demo fake).

### 1.0.103

- Main screen: the CPU percentage (with **CPU:** label) moved back to the bottom right; the
  preset header box is wider (fits 5–6 character names), with the scene, volume and settings
  boxes moved right.

### 1.0.102

- Main screen: **SAVE** moved to the bottom left and is now the last item in the cursor
  order; the old SAVE header slot shows the CPU percentage (e.g. **99%**).

### 1.0.101

- Main screen: the **+** (ADD) tile shows only the centred **+** symbol, without the ADD
  label.

### 1.0.100

- Main screen: the Resona effect tile short name is **Rsn**.

### 1.0.99

- Main screen: factory and bundled effect tiles use fixed short names (Gate, Comp, Rsna,
  Nam, Cab, Cho, Dly, Rvb, Room, Eq, Gain, Flng, Trem); the old automatic **micro** prefix
  removal is gone.

### 1.0.98

- Main screen: added 2 px spacing between the CPU digits and the **%** sign.

### 1.0.97

- Main screen: the CPU readout zero-pads single digits (e.g. **CPU:05%**) and shows only
  the numeric value in white; **CPU:** and **%** are grey.

### 1.0.96

- Main screen: the **CPU:** readout caps at **99%** when the actual CPU is 100% or more.

### 1.0.95

- Main screen: the **CPU:%** readout now shows the actual CPU percentage, polled every
  3 seconds.

### 1.0.94

- Main screen: a full row of four effect tiles spans the full screen width, touching the
  left and right edges, keeping the 10 px gap between tiles.

### 1.0.93

- Main screen: effect tile names are vertically centred in the tile.

### 1.0.92

- Main screen: effect tile names are now a single top-aligned line at scale 3, truncated
  to whatever fits the tile width.

### 1.0.91

- Main screen: **CPU:99%** is a single pure-white text element.

### 1.0.90

- Main screen: **CPU:99%** sits 5 pixels from the bottom edge.

### 1.0.89

- Main screen: **CPU:99%** sits 10 pixels from the right edge.

### 1.0.88

- Main screen: **CPU:99%** sits 5 pixels from the right edge with **99** in pure white.

### 1.0.87

- Main screen: the **CPU:99%** readout uses the smaller scale 2 size.

### 1.0.86

- Main screen: the **CPU:99%** text is larger, filling the space below the second tile row.

### 1.0.85

- Main screen: effect tiles now form a 2x4 grid (eight tiles max including **+ ADD**)
  instead of scrolling horizontally; the **+ ADD** tile is hidden when eight effects fill
  the grid, and reordering works across both rows.

### 1.0.84

- Main screen: effect tiles are 60% as tall, four fit across the screen (up from five), and
  tile text is top-aligned inside the shorter tiles.
- Main screen: static **CPU:99%** readout added at the bottom right.

### 1.0.83

- Main screen: the effect and **+ ADD** tiles moved up so the row sits 10 pixels below
  the header row.

### 1.0.82

- Main screen: the preset/S/volume/settings/SAVE header row sits 10 pixels below the
  input/output meters.

### 1.0.81

- Main screen: the preset/S/volume/settings/SAVE header row moved up so it sits 5 pixels
  below the input/output meters, with its divider lines moved along.

### 1.0.80

- Main screen: the **IN**/**OUT** input and output meters moved up to the top edge of the
  screen.

### 1.0.79

- Main screen: the effect and **+ ADD** tiles moved up 5 pixels, leaving more space at the
  bottom of the screen.

### 1.0.78

- Main screen: removed the row of tile indicator dots shown under the pedals when the
  chain has more tiles than fit on screen.

### 1.0.77

- Migration cleanup: track the active-preset reload result accurately at boot and document
  reverting the temporary heap budget when removing the migration module.

### 1.0.76

- On boot, old-format (`RCS1` v2) presets are automatically migrated and saved to the current
  preset format, followed by a **Presets migrated** toast. Presets that cannot be migrated are
  ignored and left unsaved.

### 1.0.75

- The duplicate-RPK error message now reads **ERR: DUPLICATE RPK** instead of
  **PACK AMBIGUOUS**.

### 1.0.74

- Duplicate/OLD handling is now only applied to App-owned bundled Micro effects
  (which auto-clean old copies); non-bundled same-ID duplicates stay ordinary
  entries with no OLD label or old-version blocking.

### 1.0.73

- Micro Room version bumped to 0.3.4 (no functional change).

### 1.0.72

- Bundled Micro effects: when a newer bundled version is installed alongside an older
  copy, the old installed entry is now identified by the current bundled version/CRC and
  deleted automatically at startup or catalog refresh, leaving the newest version uniquely
  selectable. Duplicate ordering now follows the entry-list scan order instead of the pool
  ID. Micro Room version bumped to 0.3.3 for testing; no functional change.

### 1.0.71

- Web editor (Editor 1.0.40): removed the **Top bar controls border width**, **border color**
  and **padding** touch settings; their defaults (2px, LightGray `#d3d3d3`, 9px) are now
  applied directly.

### 1.0.70

- Web editor (Editor 1.0.39): toast messages span the full editor width with square corners.
  The scene buttons now name the current scene (**Delete Scene: S2**), and when on S2–S5 a
  **Duplicate Scene: S2** convenience button appears after **Add Scene**.

### 1.0.69

- Web editor (Editor 1.0.38): top bar control defaults are now border width **2px**, border
  color **LightGray** (`#d3d3d3`) and padding **9px**. The three top bar controls always
  share the same height, and the focus border/outline on them is removed.

### 1.0.68

- Web editor (Editor 1.0.37): Touch Control Settings gained **Top bar controls border width**
  (px, default 1), **Top bar controls border color** (default DimGray `#696969`) and **Top
  bar controls padding** (px, default 8) for the Preset dropdown, Scene dropdown and Save
  button.

### 1.0.67

- Web editor (Editor 1.0.36): the status toast background uses the Accent color setting, and
  the **Delete Scene** button is renamed to **Delete Current Scene**.

### 1.0.66

- Web editor (Editor 1.0.35): the disconnected Connect button has padding `0.6rem 1.2rem`, and
  the controls row below the header has `margin-top: 0.5rem`.

### 1.0.65

- Web editor (Editor 1.0.34): connection controls share one row below the header — while
  disconnected, Install app is left and Connection type is right; while connected, Device
  Manager and Install app are both left (Connection type is hidden).

### 1.0.64

- Web editor (Editor 1.0.33): below the header, Connection type is on its own right-aligned
  row (hidden once connected), with Device Manager and Install app on a second left-aligned
  row.

### 1.0.63

- Web editor (Editor 1.0.32): Connect/Disconnect is now the only button inline with the
  RBOX95 Editor header, aligned right; Connection type, Device Manager and Install app
  appear below the header in that order.

### 1.0.62

- Web editor (Editor 1.0.31): the Connect/Disconnect button is aligned to the right of the
  header, and the Device Manager button now sits on its own row below the header.

### 1.0.61

- Web editor (Editor 1.0.30): the **FX block section background color** setting is removed;
  FX block sections now use the page background color.

### 1.0.60

- Web editor (Editor 1.0.29): the custom MIDI **Value translation** option now reads
  **Normalized (0-127 spans full range)**.

### 1.0.59

- Web editor (Editor 1.0.28): **Popup colour** and **FX head active background color** are
  combined into one **Accent color** setting (default DodgerBlue `#1e90ff`), which also
  colors the Connect button while disconnected. The Disconnect button uses the normal button
  colors.

### 1.0.58

- Web editor (Editor 1.0.27): the top bar Save preset button (💾) now saves the selected
  preset on a single press; the press-again confirmation is removed.

### 1.0.57

- Web editor (Editor 1.0.26): the GATE factory effect's **Type** parameter is now a
  full-width dropdown with the label inside its options (**TYPE: Gate** / **TYPE: Auto
  Gate**).

### 1.0.56

- Web editor (Editor 1.0.25): FX block padding changed to `.6rem 0.3rem`.

### 1.0.55

- Web editor (Editor 1.0.24): FX headers now have padding `0.3rem 0.8rem` and border radius
  `3px`; FX block margins remain `.6rem 0`.

### 1.0.54

- Web editor (Editor 1.0.23): the **Connect** button background now follows the **Popup
  colour** setting (with contrasting text).

### 1.0.53

- Web editor (Editor 1.0.22): the **Popup colour** setting now uses the color picker instead
  of a hex text field; FX head active background color default remains DodgerBlue
  (`#1e90ff`).

### 1.0.52

- Web editor (Editor 1.0.21): top bar background default is WhiteSmoke (`#f5f5f5`) and top
  bar controls background default is GhostWhite (`#f8f8ff`).

### 1.0.51

- Web editor (Editor 1.0.20): color defaults changed — top bar **WhiteSmoke** (`#f5f5f5`),
  page and FX block sections **Jet Black** (`#343434`). Touch Control Settings gained **FX
  head active background color** (default DodgerBlue `#1e90ff`), used as the background of
  the active FX block's header.

### 1.0.50

- Web editor (Editor 1.0.19): non-active FX block sections are now shown at opacity 0.8.

### 1.0.49

- Web editor (Editor 1.0.18): the borders around each FX block section are removed.

### 1.0.48

- Web editor (Editor 1.0.17): the Preset dropdown, Scene dropdown and Save button background
  color settings are combined into one **Top bar controls background color** picker (default
  AliceBlue). Page background default changed to **Gray Brown** (`#3d3635`) and FX block
  section background default to **SteelBlue** (`#4682b4`).

### 1.0.47

- Web editor (Editor 1.0.16): Touch Control Settings gained an **FX block section background
  color** picker (default Gunmetal, matching the default page background).

### 1.0.46

- Web editor (Editor 1.0.15): color defaults changed — popup colour and top bar
  **DodgerBlue** (`#1e90ff`), page **Gunmetal** (`#2c3539`), preset/scene dropdowns and
  Save button **AliceBlue** (`#f0f8ff`).

### 1.0.45

- Web editor (Editor 1.0.14): Touch Control Settings gained color pickers for **Preset
  dropdown background color**, **Scene dropdown background color** and **Save button
  background color**.

### 1.0.44

- Web editor (Editor 1.0.13): the color picker now lists the 139 W3C-labeled color names first,
  followed by the remaining Computer Hope color names.

### 1.0.43

- Web editor (Editor 1.0.12): the **Top bar background color** and **Page background color**
  controls now open a full-page color picker overlay with every color shown in its own
  background, instead of a native dropdown (whose option colors did not render on Chrome
  Android). Choosing a color applies it and closes the picker.

### 1.0.42

- Web editor (Editor 1.0.11): the top bar is hidden while disconnected. Touch Control
  Settings gained **Top bar background color** and **Page background color** dropdowns,
  listing every color from the Computer Hope HTML color table, with each option shown in
  its own background color.

### 1.0.41

- Web editor (Editor 1.0.10): the top bar background is now blue.

### 1.0.40

- Web editor (Editor 1.0.9): Preset dropdown entries now read **1: name** (instead of
  **PRESET 1 — name**), and the **Presets** and **Scenes** sections now sit below **Add an
  effect**.

### 1.0.39

- Web editor (Editor 1.0.8): clicking the top bar no longer scrolls the page to the top.

### 1.0.38

- Web editor (Editor 1.0.7): the top bar now holds the Presets dropdown (50%), Scenes dropdown
  (25%) and Save button (25%, shown as **💾**). The old Presets/Scenes dropdowns are removed
  from their sections, while the related buttons and notes stay in place. Status text is no
  longer in the top bar: it appears as a toast below the top bar and persists as normal text
  below the editor version information.

### 1.0.37

- Web editor (Editor 1.0.6): **Add an effect** no longer shows the visible label beside
  the effect dropdown; the dropdown now uses the full width like the Presets dropdown.

### 1.0.36

- Web editor (Editor 1.0.5): **More..** now includes **Export All Presets (zip)** after **Import
  Preset**. It asks **Export all presets in zip format?**, switches through the saved presets
  (showing the loading indicator on USB and Bluetooth), downloads each as a JSON file in the
  same format as **Export Preset** inside one zip, skips presets that fail and reports them, and
  restores the original preset afterwards.

### 1.0.35

- Boot LED: the startup blink period is now 500 ms (250 ms white / 250 ms
  black per cycle, three cycles), followed by the steady-white hold until
  Encoder 1 or Encoder 2 is moved or pressed.

### 1.0.34

- Boot LED: the startup blink period is now 250 ms (125 ms white / 125 ms
  black per cycle, three cycles). After blinking, the light stays steady
  white until Encoder 1 or Encoder 2 is moved or pressed, then returns to
  the normal LED meanings.

### 1.0.33

- Boot LED: on startup the status light blinks white/black three times
  (500 ms per colour, 3 s in total), then returns to the normal LED
  meanings (hover, edit, pulse, bypass).

### 1.0.32

- Version detection fixes: duplicate versions are grouped by pack ID only and only
  among valid addable entries; App-owned newest versions are pinned before the ID-only
  lookup; old-version refusal from the web editor no longer marks the Box dirty; SOLO
  can still audition an old version (adding an old version remains blocked).
- Web editor import (Editor 1.0.4): phase-2 add/parameter failures skip only that
  effect, and an import where no effect can be found is cancelled before clearing the
  current preset.

### 1.0.31

- Web editor import (Editor 1.0.3): effects that cannot be mapped are skipped and
  the remaining effects are imported; one alert afterwards lists the effects that
  could not be found. When any effect is missing, scenes and Preset Settings are
  skipped.

### 1.0.30

- Saved preset records no longer store `pack_crc32`; RPK effects are identified
  by their pack ID only. Existing JSON preset export/import is unchanged and
  compatible.

### 1.0.29

- Installed effect versions: when two versions of the same effect are installed (matched by
  name or effect ID), the newest version is shown normally and older versions are listed as
  **EFFECT NAME (OLD)**. Adding an old version is refused with the flash message **OLD VERSION**,
  and presets always load the newest installed version instead of an older one. The web editor
  (Editor 1.0.2) lists old versions as `(OLD)`, refuses them with the same message, and import
  picks the newest entry.

### 1.0.28

- **Scene Fade Speed** minimum is now 90 ms: values below 90 are treated as 0 (disabled/ignored)
  on the device, and the web editor accepts 0 or 90–3000 ms.

### 1.0.27

- Main screen: parallel-effect tiles now show a white line along the bottom as well,
  symmetric to the line above the name.

### 1.0.26

- Main screen: effect tiles now have rounded corners.

### 1.0.25

- Removed the temporary **MIGRATE PRESETS** option and boot reminder. Old-format presets
  (`RCS1`) stay untouched on flash and read as blank slots until that slot is saved.

### 1.0.24

- Web editor demo: added a bottom-of-page link back to the live editor
  (**THIS IS A DEMO EDITOR. CLICK HERE TO GO BACK TO THE LIVE EDITOR.**).

### 1.0.23

- Web editor demo: removed the `JClones*`, `sdk*` and `reverb2` effects from the demo
  effect catalog.

### 1.0.22

- Web editor: added editor versioning (**Editor 1.0.1**). The connected header now shows
  `RBOX95 <app version> · Editor 1.0.1` (port label removed); **Editor protocol 1.** moved
  into the "Open this page in Chrome or Edge" help text; **?demo=1** there now links to the
  demo URL.

### 1.0.21

- Web editor: renaming a preset now removes invalid (non-printable-ASCII) characters and
  truncates the name to 5 characters before saving instead of rejecting the rename.

### 1.0.20

- Parallel fixes from review: settings saves/empty-slot/reload-store now roll back or
  fail instead of leaving the indicators out of sync when a graph rebuild is refused;
  the **PARALLEL** indicators (Box line and web-editor badge) now hide for missing-RPK
  placeholders and while the preset is bypassed; `cg_rebuild_parallel()` clamps an
  invalid mix to 50. AGENTS.md now names the full editor_cloudflare.sh path.

### 1.0.19

- Fixed **LOAD FAILED** when loading a preset that falls back to the destroy-first
  load path (for example preset 10): the dry graph commit duplicated the output routes,
  so the platform rejected it and the load aborted.

### 1.0.18

- Preset Settings: **PARALLEL** now accepts only block numbers 1–7; 8 is invalid because
  block 8 has no next block to run in parallel with.

### 1.0.17

- Parallel effects indicators: on the Box main page, both rectangles in the active parallel
  pair show a white line inside the upper part of the rectangle above the name (name position
  unchanged). In the web editor, the two parallel effects show the label **PARALLEL** instead
  of **FACTORY**/**RPK**.

### 1.0.16

- Preset Settings: new **PARALLEL** (block number 1–7) and optional **PARALLEL_MIX** (1–100,
  default 50) keys run the chosen effect block in parallel with the next block and mix their
  outputs (PARALLEL_MIX to the chosen block, the remainder to the next) into the following
  effect block or the chain output. Both blocks must be on; invalid settings fall back to the
  normal serial chain. Active preset settings saved in the web editor apply immediately; other
  presets apply on load. Web editor Preset Settings includes both keys with validation,
  export/import, and demo support.

### 1.0.15

- Micro Room version bumped to 0.3.2 (no functional change).

### 1.0.14

- Preset migration is now resumable and waits for each converted preset's write to commit
  before marking it done; it no longer disappears after a new-format preset is saved, and it
  stops instead of rebooting when a write fails. Saves prefer appending a new record before
  overwriting the old one, and conversion fits maximum-size old records.
- Scene switching from the Box UI now retargets a running scene fade from the current values
  (like MIDI and the web editor); manual parameter edits finish the fade first. Changing
  **SCENE_FADE_SPEED** while a fade is running retimes it.
- Web editor: importing a preset without a settings object clears the overwritten preset's
  settings; import waits for pending preset writes before setting them and reports a settings
  failure as a partial import instead of "import failed". Preset settings paging is bounds-checked,
  out-of-range fade values are kept opaque instead of accepted, and the Box/demo `FULL` status
  matches. Demo Save As copies settings like the Box.
- Box: RENAME is refused while a preset write is queued, loading an empty slot mid-fade finishes
  the fade first, malformed/duplicate `PST1` sections no longer reject the whole preset, and
  `SET_PRESET_SETTINGS` reports `FULL` when the record no longer fits.
- Main screen: disabled effect tiles dim their text too.
- Bundled Micro effects clamp parameter values to their declared range; Micro Room's internal
  block defaults match its shipped defaults.
- Removed unused generated pedal-art include and committed `.DS_Store` files.

### 1.0.13

- Main screen: Micro Flanger and Micro Centaur now use the teal tile colour, and Micro
  Gain and Micro EQ use light grey (`#8B8B8B`).

### 1.0.12

- Main screen: the Gate effect tile is now light grey (`#8B8B8B`), matching Compressor.

### 1.0.11

- Main screen: the Compressor effect tile is now light grey (`#8B8B8B`) instead of dark
  grey.

### 1.0.10

- Main screen: effect tile text is left-aligned and starts at the same top position
  whether it uses one line or two (so NAM sits at the same height as the first line of
  two-line names like DELAY).

### 1.0.9

- Main screen: effect tile text always uses the NAM-size font; names longer than four
  characters wrap across two lines (e.g. DELAY as DEL / AY) and text beyond two lines
  is truncated.

### 1.0.8

- Main screen: effect names starting with **Micro** show without the word **Micro** on
  the effect tile (for example **Micro Delay** displays **DELAY**).

### 1.0.7

- Main screen: factory effects also show as coloured rectangles with white effect names;
  RPK effects use their per-effect colours (Micro Delay/Reverb/Room green, Micro
  Tremolo/Chorus teal, other RPK effects violet). Off effects are dimmed.

### 1.0.6

- Main screen: RPK effects now show as a plain white rectangle (same size as the pedal
  artwork, no border) with the effect name in the same place.

### 1.0.5

- Web editor: connecting over Bluetooth LE now keeps the Bluetooth loading state visible until
  the preset data has loaded.

### 1.0.4

- Web editor: uses the self-hosted Google Sans Code font, cached with the installed PWA for
  offline use.

### 1.0.3

- Micro Room's defaults are retuned: Mix 18 %, Decay 1.5 s, Damping 80 %,
  Diffusion 35 %, Pre-Delay 3 ms. Saved presets keep their own settings — the new
  defaults apply when you add Micro Room fresh.

### 1.0.2

- Main screen: input and output level meters now map the platform's 0–9 levels
  correctly across the 10 segments, instead of clamping the top level and reaching
  full scale (red) too early.

### 1.0.1

- Settings: the dot next to **GLOBAL EQ** now only appears when Global EQ is enabled
  (previously it was always shown).

### 1.0.0

- Web editor: toggle and choice parameter controls are now dropdowns with the parameter name
  inside each option (for example **ENABLE: ON** / **ENABLE: OFF**), with no separate label.
  The NAM, Resona and Cab model dropdowns also lost their **Model** label, with **MODEL: AUTO**
  shown in the first option. The Presets **...** button is now labelled **More..**. Add Preset
  Setting now pre-fills **Scene Fade Speed** with 1500.

### 0.2.166

- The bundled Micro effects no longer carry their own screens — RBOX95's editor
  rows are used everywhere (solo mode shows the "no screen" page for them). The
  effects themselves are unchanged and much smaller; saved presets are unaffected.

### 0.2.165

- Micro Room (a lightweight Schroeder reverb running at half rate — darker and
  smoother, and cheaper on CPU than Micro Reverb) now ships bundled with RBOX95:
  installing RBOX95 also installs it, ready to add from the ADD EFFECT page.
  Presets saved with Micro Room keep working and pick up its updated knob steps.

### 0.2.164

- Web editor Preset Settings key renamed from `FADE_SPEED` to `SCENE_FADE_SPEED` (label
  remains **Scene Fade Speed**; stored key ID 1 and device behavior are unchanged; old
  `FADE_SPEED` keys in exported files are no longer recognized).

### 0.2.163

- Preset Settings storage moved to a compact typed TLV section (`PST1` v2: key ID + value
  length + 7-bit-safe value; Scene Fade Speed is key 1, a 16-bit 7-bit-encoded millisecond
  value). Old text Preset Settings data is ignored and overwritten on save.
- Web editor Preset Settings uses the same key IDs/labels; preset export/import still uses the
  readable key/value object.

### 0.2.162

- Web editor Export Preset now writes Preset Settings as a key/value object (for example
  `"settings": {"FADE_SPEED": "250"}`); Import Preset expects that key/value object format.

### 0.2.161

- Web editor Preset Settings: each setting displays its friendly name (for example **Scene Fade
  Speed** instead of `FADE_SPEED`), the Add form uses **Name** for the key selector, and the
  **Scene Fade Speed** help text now notes the 0–3000 ms range.

### 0.2.160

- Preset Settings: a new **Preset Settings** section in the web editor (after **Add an effect**)
  lists the current preset's saved settings with **Edit** / **Delete** and an **Add Preset Setting**
  button. Keys come from a predefined list (currently **FADE_SPEED**) with web-only help and
  validation; the same key cannot repeat on one preset. Settings are stored with the preset.
- **FADE_SPEED** (0–3000 ms): when switching scenes on a preset with this setting, the changed
  parameters now fade gradually over the given time; absent, zero or invalid values keep the
  previous instant scene switching.

### 0.2.159

- Temporary **MIGRATE PRESETS** option (last Settings row): shown only while the box still
  holds presets from the older preset format and no preset has been saved in the new format
  yet. Selecting it converts the old presets on the box to the new format and restarts the
  box. At boot on such a box, a notice reads **GO TO SETTINGS TO MIGRATE YOUR PRESETS.**

### 0.2.158

- Internal: the new preset-record parser rejects out-of-range bypass, enabled and effect
  engine bytes; valid presets are unchanged.

### 0.2.157

- Preset storage uses a new section-based format (no sound or control changes).
  Presets saved by earlier versions are not converted: they read as blank slots, and
  their stored data stays on the box until you save a preset into that slot again.

### 0.2.156

- Support for the **Multiverb** (`org.vard.multiverb`), **ITG BOMBDROP DSP**
  (`org.itg.bombdrop-dsp`), **Error** (`org.example.error`), **Capture AMP GAIN**
  (`com.captureampgain.resona`), **Capture Tone EQ** (`org.example.capture-tone-eq`),
  **Microtubes X Ultra** (`org.example.darkglass`), **Psychedelic Bass** (`org.example.my-effect`),
  **Sitar** (`com.gr55.sitar`), **Grand Organ** (`org.example.grand-organ`), **Guitar Synth**
  (`org.local.guitar-synth`), **Rockman** (`org.example.rockman`), **My Effect**
  (`org.example.my-effect`), **cali76** (`org.example.cali76`), **BASS EQ（PARA）**
  (`org.example.bass-eq-para`), **Reflections** (`org.example.reflections`), **BASS EQ(NORMAL)**
  (`org.example.bass-eq-normal`), **BASS EQ(HEAVY)** (`org.example.bass-eq-heavy`), **Proeq4**
  (`org.example.proeq4`), **BASS COMP** (`org.example.bass-comp`), **BASS MICRO SYNTH**
  (`org.example.bass-micro-synth`), **X BASS DRIVE** (`org.example.x-bass-drive`), **Vowel Choir**
  (`org.resona.sound.vowel-choir`), **Tuned Ring** (`org.resona.sound.tuned-ring`), **Spiral Echo**
  (`org.resona.sound.spiral-echo`), **Shard Echo** (`org.resona.sound.shard-echo`), **Grain Cloud**
  (`org.resona.sound.grain-cloud`), **Dust Memory** (`org.resona.sound.dust-memory`), **Bounce Echo**
  (`org.resona.sound.bounce-echo`) and **Glitch Grid** (`org.resona.sound.glitch-grid`) RPK
  effects: they can now be added from the ADD EFFECT page and from the web editor once the
  pack is installed on the box.
- The standalone SDK example block packs (`sdk_*`) are no longer in the compiled fallback
  catalog: on firmware without `entry_pack_id()` they show as `ID ?` unless their ID is saved
  in the web editor's user catalog; newer firmware still resolves them by their pack ID.

### 0.2.155

- Web editor preset export/import: presets now include **scenes** (only changed effect blocks
  per scene, relative to S1). Import automatically saves the current preset, then creates and
  saves each imported scene in turn; importing replaces any scenes already in the current
  preset. Exporting a preset with scenes temporarily switches scenes on the Box (it asks first
  if there are unsaved changes).

### 0.2.154

- Web editor preset export: filename now includes the preset name
  (`rbox95-preset-<slot>-<name>-<date>.json`), and the JSON was simplified to one readable
  effect object per chain slot with only the data needed to recreate it (no duplicate
  `machine` block, ranges, steps, defaults, or units). Import always applies to the current
  preset and ignores the exported slot number.

### 0.2.153

- Web editor: added a **...** button after **Save As** that reveals **Export Preset** (downloads
  the current chain as readable JSON, including effect IDs, models and named parameters) and
  **Import Preset** (recreates the chain from an exported JSON file step by step through the
  existing editor protocol).

### 0.2.152

- Web editor: changing a preset now uses the Bluetooth loading state.

### 0.2.151

- Web editor: saving a preset now uses the Bluetooth loading state.

### 0.2.150

- ADD EFFECT / SOLO EFFECT list: installed effects now show **RPK** instead of
  **PACK** (and **INVALID RPK** instead of **INVALID PACK**).

### 0.2.149

- Built-in MIDI CC changed: **CC20** = preset down, **CC21** = preset up,
  **CC22** = scene down, **CC23** = scene up (CC24 still selects scenes directly).

### 0.2.148

- Web editor: changing the model on NAM, Resona and Cab effects now uses the Bluetooth loading
  state.

### 0.2.147

- Web editor: loading emoji defaults changed to **💿**, 60 px, 900 ms fade speed, and 0.5
  starting opacity.

### 0.2.146

- Web editor Touch Control Settings: added **Loading emoji character** and **Loading emoji
  fade starting opacity** controls.

### 0.2.145

- Web editor: removing an effect now also shows the Bluetooth loading state. During BLE
  loading states (and preview) a 🌏 emoji fades in the middle of the screen; Touch Control
  Settings adds **Loading emoji font size**, **Loading emoji fade speed**, and a **Preview
  loading emoji** button (click anywhere to dismiss).

### 0.2.144

- Web editor: over Bluetooth LE, adding an effect, toggling an effect on/off, or moving an
  effect in the chain fades the page and blocks pointer events until the action finishes.

### 0.2.143

- Web editor: clicking the top bar scrolls back to the top of the page, except when
  **Save Preset** is clicked.

### 0.2.142

- Web editor: while connected, hide the connection-type selector and the "Open this page in
  Chrome or Edge..." help text; while disconnected, hide **Save Preset**.

### 0.2.141

- Web editor Device Manager: saved effect IDs are shown as a numbered list, **Custom Midi
  Control** is above **Backup your data**, and **Touch Control Settings** is the last section.

### 0.2.140

- Web editor custom MIDI controls: **Value translation** now defaults to **Normalized** for
  every new target; the add button reads **Add Custom Midi Control**; and a note under
  **Target effect** explains that only effects used in the current preset are listed.

### 0.2.139

- Web editor: removed the **Refresh** button and hid the Device Manager's
  **Batch Import/Export Effect IDs** section behind a button of the same name.

### 0.2.138

- Web editor and mobile controller Device Manager: simplified the manual Effect ID field label
  in the Save Effect ID section to **Effect ID**.

### 0.2.137

- Settings **ENC2 PRESS** / **ENC2 LONG** **CC 127** action now alternates the triggered
  value between 127 and 0 on each trigger (starting with 127), so a Toggle Effect mapping
  flips the effect on/off.

### 0.2.136

- Web editor Device Manager custom MIDI controls: target parameter now lists **Toggle Effect**
  first on every effect (CC value 0 turns the effect off, 1 or greater turns it on).
- Settings **ENC2 PRESS** and **ENC2 LONG** gained the **CC 127** action, which triggers the
  custom MIDI control mapped to CC 127 without sending a MIDI message.

### 0.2.135

- Web editor Device Manager: added **Custom Midi Control** (up to 20 entries) mapping a MIDI CC
  to a parameter of an effect type in the current chain, with Direct or Normalized value
  translation, an optional preset filter (0 = all presets), and Delete (no edit). Targets are
  limited to effects in the current active chain; the box applies the first matching entry in
  list order. Stored in app_store (preserved with old firmware and included in backup/restore).

### 0.2.134

- Support for the **Vibe Mini** (`org.vard.vibe-mini`) RPK effect: it can now be added from
  the ADD EFFECT page and from the web editor once the pack is installed on the box.

### 0.2.133

- Web editor: Bluetooth LE connection support is back: choose **Bluetooth LE** under
  **Connection** (defaulted on phones) to connect over Web Bluetooth, with BLE-safe reply
  paging so model, parameter, pack and saved-ID lists stay within the BLE MIDI message limit.
  USB MIDI behaviour is unchanged.

### 0.2.132

- Support for the **TOiRE-2A** (`com.livtra.toire-2a`), **Micro Centaur** (`org.rbox95.centaur`),
  **Harmonizer DSP** (`org.itg.harmonizer-dsp`), **ITG Aurora Delay DSP**
  (`org.itg.aurora-dsp`), **ITG Chaos Freeze** (`org.itg.freeze-dsp`), **ITG DROP DSP**
  (`org.itg.drop-dsp`), **ITG FEEDBACKER DSP** (`org.itg.feedbacker-dsp`), **ITG PitchBender
  DSP** (`org.itg.pitchbender-dsp`), **TOiRE-76** (`com.kianamirayi.toire-76-resona`),
  **TOiRE-TuneBoost** (`com.livtra.toire-tuneboost`) and **Vibe LX** (`org.vard.vibe-lx`) RPK
  effects: they can now be added from the ADD EFFECT page and from the web editor once the
  pack is installed on the box.

### 0.2.131

- Settings: MUTE MODE is no longer persisted — it resets to OFF when the box restarts.
  Existing saved settings remain valid; no data is cleared.

### 0.2.129

- No functional changes; documentation moved to `manual.md`.

### 0.2.128

- Removed the main-screen CPU/memory readout.

### 0.2.121

- Bluetooth MIDI control (Lab Control app and BLE hosts) now works reliably: status
  replies stay within the BLE message limit (parameters, models, packs and saved IDs
  are paged in smaller pages, and long effect names are shortened only when a full
  8-effect chain would exceed the limit), so the Box no longer goes silent while the
  editor or mobile controller is loading models/parameters.

### 0.2.120

- The bundled Micro effects' knobs now move consistently: percent controls in 1 %
  steps, and the chorus/flanger/tremolo rate knobs are logarithmic for finer slow
  sweeps. Saved presets are unaffected.

### 0.2.119

- Presets using the bundled Micro effects now store the bundled effect IDs directly.

### 0.2.118

- The Micro Gain, Micro EQ, Micro Delay, Micro Reverb, Micro Chorus, Micro Flanger and
  Micro Tremolo effects now ship bundled with RBOX95: installing RBOX95 also installs
  the seven effects, so they are ready to add from the ADD EFFECT page right away.
  Presets saved with these effects keep working.

### 0.2.117

- Web editor: holding the −/+ edge buttons on an effect control now keeps stepping the value
  after a delay. Two new Touch settings control it: "Long-press delay" (ms before the repeat
  starts, default 100) and "Long-press rate" (steps per second, default 17). A "Reset Default"
  button in Touch Control Settings restores all defaults and deletes the saved cookie.

### 0.2.116

- Web editor: the Preset and Scene dropdowns now span the full width, and Add Scene/Delete Scene
  sit below the Scene dropdown.

### 0.2.115

- Web editor: the Rename and Save As buttons now sit below the preset dropdown instead of beside
  it.

### 0.2.114

- Web editor: the Remove button now sits at the right end of the effect tools row.

### 0.2.113

- Web editor: the On switch now sits at the top-right of each effect block, and the Model/Type
  dropdowns moved below the reorder/remove buttons.

### 0.2.112

- Web editor: preset dropdown entries now read "PRESET X" instead of "PATCH X".

### 0.2.111

- Web editor: removed the "Preset" and "Scene" labels next to their dropdowns, and all dropdowns
  now use 8px padding.

### 0.2.110

- Web editor: the CPU-max detail message now reads "The Box has run out of CPU and disabled an
  effect. Remove the effect with the red dot on the device and try again."

### 0.2.127

- Web editor PWA: the canonical install/start URL is now the official GitHub Pages
  editor address, https://asibal.github.io/rbox95/editor/ (the manifest `id`,
  `start_url`, and `scope` point there). The legacy standalone Web Manager address
  (`/web/`) now automatically redirects to the same editor URL.

### 0.2.109

- Web editor: the fixed top bar now uses the same 880px maximum width as the page body, so its
  contents align with the page column on wide screens.

### 0.2.108

- CPU-max detection now lives entirely on the Box: it records the CPU before each add and
  1 second after each add/remove (whether changed from the Box or the web editor) and sets
  its cpu_max flag on a drop of more than 10 points. The web editor no longer compares
  anything — 1.5 seconds after an add/remove it just reads back the recorded CPU % and flag.

### 0.2.107

- On the Box itself, adding an effect from the ADD page now also runs the CPU check 1 second
  later: if the CPU dropped by more than 10 points versus the last recorded value, the
  "EFFECT ADDED" toast is replaced by "CPU Maxed" (no percentage shown). Adds made from the web
  editor are exempt — the editor already runs the same check there.

### 0.2.106

- Web editor: a successful add now shows "Effect Added" immediately; the CPU is polled once, 1 s
  later, and the status then updates to "Effect Added (CPU: X%)" — or "CPU Maxed (CPU: X%)" if the
  CPU dropped by more than 10 points versus the last recorded value.

### 0.2.105

- Web editor CPU-max detection reworked: the fault-flag watching (and the Box-screen toast) are
  removed. The editor now records the CPU once after each successful add/remove; if an add makes
  the CPU drop by more than 10 points versus the last recorded value, it assumes the Box ran out
  of CPU and shows "CPU Maxed (CPU: X%)".

### 0.2.104

- Web editor: loading a new preset now clears the top-bar status and the Add-effect error detail
  left over from the previous preset.

### 0.2.103

- Web editor add-effect errors are no longer modal alerts: the short error (No memory / CPU max /
  Chain full) shows in the top-bar status and the detail stays under the Add-effect dropdown. A
  successful add now polls the Box CPU once and reports it in the status, e.g. "Effect Added
  (CPU: 55%)".

### 0.2.102

- The web editor now alerts specifically when the Box refuses an added effect for lack of memory
  (NO MEMORY — nothing is added, remove an effect and retry) or CPU budget, and detects a CPU
  overload that disables an effect shortly after an add (NOT ENOUGH CPU alert naming the disabled
  effect; free CPU and use Settings > Reload Effects on the Box to bring it back). The Box screen
  also shows NOT ENOUGH CPU when its CPU guard disables an effect.

### 0.2.101

- The Web Manager and the web editor are now installable web apps (PWAs): in Chrome on
  desktop or Android, use the ⋮ menu → **Install app** (or the **Install app** button on
  the page) to add them to the home screen/dock, and they launch offline in their own
  window. Connecting to the Box is unchanged: Chrome or Edge over USB MIDI — on
  Android too, where recent Chrome supports Web MIDI over USB: plug the Box in by
  USB-C, press **Connect**, and allow Chrome's MIDI permission prompt.

### 0.2.100

- Internal: leaner steady-state polling — the status LED is only signalled on change, the MIDI channel is read on a timer instead of per message, editor row counts no longer rebuild rows, the input policy syncs once per event, and settings saves reuse the cached settings image (no sound or control changes).

### 0.2.99

- Internal: startup enumerates the effect/model library once instead of twice and reuses the already-read active preset for the first load (no sound or control changes).

### 0.2.98

- Internal: scene switching does its live-state check in a single pass and only snapshots rollback data when a scene actually turns an effect on or off (no sound or control changes).

### 0.2.97

- Spinning through preset steps or models no longer reloads/recreates the effect on every detent: the first preset step still loads instantly, rapid steps load once the knob rests, and model names scroll immediately while the sound switches at rest.

### 0.2.96

- Preset switching no longer drops to dry while the new preset loads: effects that carry over are reused in place, and replacements are prepared before the switch happens. Reloading the current preset when nothing was changed is now skipped entirely.

### 0.2.95

- Internal: effect parameter metadata is now cached per instance, speeding up preset loads, scene switches and editor redraws (no sound or control changes).

### 0.2.94

- Internal: preset-load and startup timing lines added to the device log (no sound or control changes).

### 0.2.93

- Support for the 26 SDK block RPK effects (`sdk_allpass`, `sdk_chorus`, `sdk_clip`, `sdk_comb`,
  `sdk_compressor`, `sdk_crush`, `sdk_delay`, `sdk_delayline`, `sdk_drive`, `sdk_eq`, `sdk_filter`,
  `sdk_flanger`, `sdk_fold`, `sdk_gain`, `sdk_gate`, `sdk_mixer`, `sdk_multiply`, `sdk_onepole`,
  `sdk_phase`, `sdk_phaser`, `sdk_polezero`, `sdk_rectify`, `sdk_reverb`, `sdk_room`, `sdk_tremolo`,
  `sdk_unitdelay`): they can now be added from the ADD EFFECT page and from the web editor once the
  pack is installed on the box.

### 0.2.92

- On the Box screen, a volume of 100 now displays as 99 (in the header readout and the volume
  popup; the actual volume setting is unchanged), and the header volume readout is drawn larger.

### 0.2.91

- Preset 1's placeholder name on the Box screen and in the web editor is now **RBOX**. Newly
  saved presets now store a blank name by default (instead of `PATCH n`); existing saved names
  are untouched. On the Box screen a blank preset name now shows as blank (just the number),
  except preset 1, which shows **RBOX**.

### 0.2.90

- Preset names set in the web editor are now limited to 5 characters (older longer names
  still load and display). The **S** box on the Box screen no longer shows scene dots; the
  scene label is drawn larger, filling the box.

### 0.2.89

- The preset header line on the Box screen now always uses maximum-size text, cropped to the
  width of the header box when the preset name is long.

### 0.2.88

- The preset header on the Box screen is now one line — preset number and name together
  (e.g. `1 RBOX95`) — sized to fill the header box, with long names cropped to fit.

### 0.2.87

- Preset 1 now shows **RBOX95** as its placeholder name on the Box screen and in the web editor
  while it is empty or has no name of its own.

### 0.2.86

- In the web editor, the preset row now has **Rename** (renames the selected preset on the Box,
  web only) and **Save As** (asks for a preset number and stores the playing chain there) buttons.

### 0.2.85

- In the Web Manager, the page and the status bar are now centered in the browser window.

### 0.2.84

- In the Web Manager, the status line is now a fixed black header bar with neon-green text
  that stays visible at the top of the page. Export effect IDs and Import effect IDs now
  each have their own heading and JSON text box.

### 0.2.83

- In the Web Manager, after an import the page now scrolls back to the top so the bold
  status line showing the result is visible.

### 0.2.82

- In the Web Manager, an invalid Effect IDs JSON on Import now shows the error in an alert box
  (and still imports nothing).

### 0.2.81

- Web Manager **Export effect IDs (json)** now writes `{"name","id"}` pairs instead of bare ID
  strings, so an imported list keeps the effect names the box uses to map each ID to an
  installed effect.

### 0.2.80

- The Web Manager gained **Export effect IDs (json)** and **Import effect IDs (json)** buttons
  with a text box: export your saved effect IDs as a JSON list, or paste such a list to save
  those IDs on the box (duplicates are skipped; invalid JSON shows an error and imports nothing).

### 0.2.79

- The scene box on the main page now reads just **S** while a preset has no S2–S5 scenes;
  it shows the scene number (**S1**–**S5**) as soon as an extra scene exists.

### 0.2.78

- Switching scenes no longer saves the preset automatically: unsaved tweaks are discarded
  on a scene switch (press **SAVE** first to keep them), and entering an RPK solo effect
  no longer snapshots the live chain — returning reloads the saved preset. Fewer writes
  to storage for the same playing.

### 0.2.77

- Settings **CPU** and **MEMORY** rows are combined into one **CPU/MEM** row (`99% 99%`).
  **BLE MIDI**, **RELOAD EFFECTS** and **RESTART DEVICE** moved to the last three Settings rows.

### 0.2.76

- The web editor gained a **Scenes** row below the presets: pick S1–S5 to switch scenes on
  the Box, **Add Scene** to copy the current scene as a new one, and **Delete Scene** to
  remove the active scene (back to S1).

### 0.2.75

- The web editor and the Web Manager page can now connect to the Box over **Bluetooth LE**
  (choose it instead of USB MIDI): in Chrome on Android or desktop, over an HTTPS page, pick
  the Box's MIDI device. USB MIDI behaviour is unchanged.

### 0.2.74

- **ENC2 LONG** in Settings now defaults to **NONE** (it was **BYPASS**), so by default
  Encoder 2 press acts on press-down on the main page instead of on release. Settings
  already saved on a Box keep their chosen values; change **ENC2 LONG** to **NONE** there
  to get the new default behaviour.

### 0.2.73

- The Settings **SOLO EFFECT** row now reads **SELECT** instead of OPEN.

### 0.2.72

- Setting **ENC2 PRESS** to **NONE** no longer makes clicking Encoder 2 act as the Back
  button; it now does nothing, as it did before that behaviour was added.

### 0.2.71

- The combined Settings **RESOURCES** row is now two read-only rows: **CPU** (`69%`-style,
  against the DSP budget) and **MEMORY** (the fullest heap). Same once-per-Settings-open
  snapshot as before.

### 0.2.70

- Fixed the app crashing ("App Crashed") when saving a preset — especially the first
  save after a fresh install. Preset saves are now written to storage in steps in the
  background; the screen shows **PRESET SAVED** as before and the preset is stored a
  moment later. Saved presets and settings are unchanged in format.