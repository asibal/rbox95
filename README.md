# RBOX95

RBOX95 is a Livtra Resona Box App that adds a multi effects chain with 8 slots. Supports RPK, factory effects, bundled effects: NAM, cab, compressor, EQ, modulations, delay, reverb. Main features: gapless scenes, parallel effects, web editor, midi support, USB wet+dry recording. Based on the original factory chain SDK code.

**IMPORTANT:** This new version requires a clean install. It will erase your existing presets. If you have an old version installed on your device, please read the migration section before installation.

## Main Features
- [RBOX95 Web Editor](https://asibal.github.io/rbox95/editor/)
- Up to 8 effects in chain (or until CPU is maxed out)
- Includes factory effects (NAM, IR/Cab, Resona, Compressor, Gate)
- 7 additional bundled effects: Delay, Reverb, Chorus, Flanger, Tremolo, EQ, Gain
- Supports RPK community effects from Livtra Creator Lab
- Parallel effects: can run Resona Capture + NAM A2 Lite Native in parallel
- 12 presets + 5 scenes per preset
- Gapless scene switching
- Effect trails and scene fade transition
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

## Web Editor
- The [RBOX95 Web Editor](https://asibal.github.io/rbox95/editor/) can be installed as an offline app (PWA) using Chrome on Android/Mac/Windows/Linux. It connects via USB or Bluetooth Midi.
- On iOS, use [MIDIWeb Browser](https://midiweb.app/) to load the web editor (Chrome/Safari on iOS currently doesn't support Web Midi)
- Import/export presets in human readable text format
- Use the Web Editor > Device Manager to backup/restore your data.

## Installing new effects (RPK)
- Install a new RPK effect to your device from the Livtra Creator Lab website.
- After installing, download the package file (RPK file).
- Restart the device (Settings > Restart Device)
- Try to add the newly installed effect in the chain. If the new effect shows "RPK", it means it's already supported and you can start using the effect (skip the next steps). If the effect shows "ID ?", you have to add the Effect ID on the next step.
- Go to [RBOX95 Web Editor](https://asibal.github.io/rbox95/editor/) > Device Manager > Save an Effect ID > select the installed effect, upload the effect RPK file, click Save.
- You can now add the new effect to your chain.

## Midi CC (Bluetooth & USB)
- 20 = Preset down
- 21 = Preset up
- 22 = Scene down
- 23 = Scene up
- 24 = Switch scene based on value (0 = S1, 1 = S2, 2 = S3, 3 = S4, 4 = S5)
- PC codes = Switch to preset number
- Map any midi CC to any effect parameter: go to Web Editor → Device Manager → **Custom Midi Control**

## Solo Effects
You can play single effects using its own UI by going to Settings > Solo effect. It will restart the device and use that as a solo effect. Long press Encoder 1 to reboot back to RBOX95. You can use this for effects like tuners that require its own custom UI (e.g. ITG STROBO TUNER).

## Tips
- Duplicate Preset: long press save, rotate Encoder 1 to select new location, press Encoder 1
- If import preset fails: the exported preset file is a human readable text file. If the import preset fails, you can open the preset file on a text editor and you will see each effect and parameter, so you can re-create your preset manually.

## CPU/DSP/memory limit
If you hit the CPU/DSP limit, the effect that uses the most CPU will be disabled from the chain. To re-enable it, free up CPU resources by removing some effects from the chain then go to Settings > Reload Effects. You can monitor the current CPU/memory usage in the CPU/MEM row near the bottom of Settings.

## Migration
Version 1.0.* requires a clean install. It will erase your existing presets. Please follow these steps to migrate your presets on the new version:
- Export each preset via the Web Editor: go to Web Editor > Presets > More > Export Preset
- This will export a single file for each preset. Double check the exported file by opening the file on a text editor. The exported file is a human readable text file. It will show the preset effects and each parameter setting. In case importing fails, you can just manually re-create them on the new version.
- Restore the Factory app: Go to Resona Creator Lab app > Click the top right icon (plug icon) > Click "Restore factory app" (bottom right) > Select "Start Fresh". This will install the Factory app and remove all installed effects.
- Install the latest version of RBOX95
- Install the other RPK effects you use, then restart the device (no need to install the bundled micro effects separately)
- Import each of your presets, then restart the device
- If import fails, try to go to Settings > Migrate Presets (if this option is available)

## Developer
RBOX95 is developed by [The Tonio Method](https://www.thetoniomethod.com/) [(YouTube)](https://www.youtube.com/@thetoniomethod)

## Complete Manual
Read the complete manual:
[https://github.com/asibal/rbox95/blob/main/manual.md](https://github.com/asibal/rbox95/blob/main/manual.md)