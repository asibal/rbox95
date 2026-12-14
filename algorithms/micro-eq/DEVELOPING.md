# Micro EQ

A Resona module: C++ that runs on the Resona Box, and on your desktop in Resona Lab.

| File | What it is |
| --- | --- |
| `src/dsp.cpp`, `src/dsp.h` | **The algorithm.** `dsp_process()` handles the host's frame count; `dsp_param()` is told when a parameter changes. Start here. |
| `src/params.h` | The parameters: a name in the enum, a line in `kParams` (name, range, default, unit). |
| `src/ui.cpp`, `src/ui.h` | The 320 x 172 screen and the two encoders. One knob per parameter by default. |
| `src/main.cpp` | The glue to the module interface. You rarely change it. |
| `blocks/` | The blocks this project uses (**Add block** copies one in and calls it from `dsp_process()`), and your own. |
| `resona.project.json` | The name, id, version and list of source files. |

The rules the algorithm follows (no heap, no C library, no waiting) are in
`docs/resona/packs.md` (and `AGENTS.md` for AI agents). **Build** runs the checks and redraws the preview; the CLI also offers `resona-lab check`;
use **Device → + → My algorithm** to load it on a compatible Resona Box.

## The algorithm (matching the built-in Global EQ)

The SDK does not expose the firmware's Global EQ filter code — the factory
app only stores its settings through `global_eq_set`/`global_eq_get`. What
the SDK does pin down (`resona_global_eq_valid` in `include/resona/platform.h`,
and the factory app's Global EQ page) is the spec this effect reproduces:

- five bands at **100, 250, 630, 1600 and 4000 Hz**, each **±15 dB**
  (−30..+30 in half-dB steps);
- a **level of ±12 dB** (−24..+24 half-dB), here the output gain knob.

The filters are the SDK's own `EqBand` block (copied verbatim to
`blocks/eq.h`): one RBJ peaking biquad per band, shoulder to shoulder in a
cascade, then a `Gain` for LEVEL. Each band's Q stays at the block default
of 1 and the shape at bell (0), so a band peaks at its labelled frequency;
make the lowest band a low shelf with `set_shape(1)` or the top one a high
shelf with `set_shape(2)` in `dsp_init` if you want the ends to reach
further. Frequencies and shapes are fixed in `src/dsp.cpp` (`dsp_init`);
only gains are parameters (`src/params.h`), stepped in 0.5 dB both in the
host parameter details (`kParamExts`) and on the box screen's knobs
(`src/ui.cpp`, `place_knob`).

Measured with sine bursts through `resona-lab render`: all knobs at 0 is
unity (0.00 dB at 50 Hz–16 kHz); 100 Hz at +12 dB gives +12.00 dB at 100 Hz,
+3.96 dB at 50 Hz and +2.55 dB at 250 Hz; 630 Hz at −15 dB gives −15.00 dB at
630 Hz; LEVEL at −12 dB gives −12.00 dB everywhere.
