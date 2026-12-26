# RBOX95

RBOX95 is a Livtra Resona "Box App" that adds a multi effects chain with 8 slots. Supports RPK, factory effects, bundled effects: NAM, cab, compressor, EQ, modulations, delay, reverb. Main features: gapless scenes, web editor, midi support, USB wet+dry recording. Based on the original factory chain SDK code.

## Main Features
- [RBOX95 Web Editor](https://asibal.github.io/rbox95/editor/)
- Up to 8 effects in chain (or until CPU is maxed out)
- Includes factory effects (NAM, IR/Cab, Resona, Compressor, Gate)
- 7 additional bundled effects: Delay, Reverb, Chorus, Flanger, Tremolo, EQ, Gain
- Can run Resona Capture + NAM A2 Lite Native + IR Cab on a single chain
- Supports RPK community effects from Livtra Creator Lab
- 12 presets + 5 scenes per preset
- Gapless scene switching
- Midi support (USB/Bluetooth)
- Wet+dry channel on USB interface
- System latency: ~5 ms

## Controls
- Same controls as the factory effect chain.
- Rotate Encoder 1 (top encoder) to navigate through the interface.
- Press Encoder 1 to select a section, then rotate to change the value.
- Long press Encoder 1 to go back.
- Rotate Encoder 2 (bottom encoder) to adjust master volume.

## Effects Chain
- Add an effect: press Add button on the chain > select an effect > select Add.
- Move an effect in chain: long press an effect > move it > press again.
- Delete an effect in chain: long press an effect > long press again.
- If an effect cannot be added (unrecognized effect ID), use Web Editor > Device Manager to save the effect ID for that effect.

## Scenes
- Create a scene: long press the scene box (**S** — shown as just `S` while no S2–S5 scenes exist, then `S1`–`S5`) > Add Scene
- Delete a scene: long press on S2/S3/S4/S5 > Delete Scene
- Duplicate a scene: long press on the scene you want to duplicate > Add Scene. The scene will be duplicated.
- You can use Encoder 2 to switch scenes. Go to Settings > ENC 2 Press > Scene.
- NOTE: once you create a scene, your effects chain will be fixed (you cannot add, delete, move effects). To edit your chain again, delete S2/S3/S4/S5 first.

## Presets
- Duplicate Preset: long press save, rotate Encoder 1 to select new location, press Encoder 1

## Web Editor
- The [RBOX95 Web Editor](https://asibal.github.io/rbox95/editor/) can be installed as an app via Chrome Android or Desktop so it can work offline.
- On iOS, use [MIDIWeb Browser](https://midiweb.app/) to load the web editor (Chrome/Safari on iOS currently doesn't support Web Midi)
- Use the Web Editor > Device Manager to backup/restore your data.

## Installing new effects (RPK)
- Install a new RPK effect to your device using the Livtra Creator Lab website.
- After installing, download the package file (RPK file).
- Restart the device (Settings > Restart Device)
- Go to [RBOX95 Web Editor](https://asibal.github.io/rbox95/editor/) > Device Manager > Connect > Save an Effect ID > select the installed effect, upload the effect RPK file, click Save.
- You can now add the new effect to your chain.

## CPU/DSP/memory limit
If you hit the CPU/DSP limit, the effect that uses the most CPU will be disabled from the chain. To re-enable it, free up CPU resources by removing some effects from the chain then go to Settings > Reload Effects. You can monitor the current CPU/memory usage in the CPU/MEM row near the bottom of Settings. The CPU/memory info is only polled once when you open Settings (not continuously). In the web editor, adding an effect the Box cannot fit in memory shows a **No memory** status with the detail under the Add-effect dropdown (the effect is not added). A successful add shows **Effect Added** at once; 1 second later the editor polls the chain CPU once, updates the status to **Effect Added (CPU: X%)**, and records it as the baseline for the next change (a successful remove polls and reports **Effect Removed (CPU: X%)** the same way). If adding an effect pushes the chain over the CPU limit, the Box disables the most expensive effect and the CPU drops instead of rising: when the delayed poll makes the CPU fall by more than 10 points versus the last recorded value, the editor assumes the chain ran out of CPU and shows **CPU Maxed (CPU: X%)**, with the detail under the Add-effect dropdown.

## Midi CC (Bluetooth & USB)
- 20 = Preset up
- 21 = Preset down
- 22 = Scene up
- 23 = Scene down
- 24 = Switch scene based on value (0 = S1, 1 = S2, 2 = S3, 3 = S4, 4 = S5)
- PC codes = Switch to preset number

## Solo Effects
You can play solo effects on its own UI by going to Settings > Solo effect. It will restart the device and use that as a solo effect. Long press Encoder 1 to reboot back to RBOX95.

## Tuner
This box app does not have a built in tuner. You need to install a tuner effect (RPK) into the device. I recommend ITG STROBO TUNER. When a tuner effect is installed, go to Settings > Solo effect > select the tuner effect. It will restart the device and use that as a solo effect. Long press Encoder 1 to reboot back to RBOX95. ITG STROBO TUNER is already supported by default, you don't have to add it to the Web Editor > Device Manager. If you installed other effects, make sure to add the RPK file using the Device Manager.
