# Micro Reverb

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

## How this algorithm was derived

This effect is a reduced, mono, re-parameterized descendant of the Resona
SDK's Room block, which is itself the SDK's adaptation of the original
Freeverb. The chain is:

```
Jezar's Freeverb (original design, credited in the SDK)
  -> Resona SDK Room block (resona/blocks/room.h; tunings rescaled 44.1 -> 48 kHz)
    -> this effect's FreeVerb block (blocks/freeverb.h)
```

### References used when writing the code

Only the following were consulted when `blocks/freeverb.h` was written; no
other Freeverb implementation was used as a source:

1. **Resona SDK pinned `room.h`** (the Room/Freeverb block). This supplied:
   the comb and all-pass tuning constants at 48 kHz, the damped-comb filter
   law (`damp1 = damping * 0.4`, `damp2 = 1 - damp1`), the all-pass
   coefficient (0.5), the comb input scale (0.015), the wet scale (x3), the
   empty-room feedback scaling (`feedback = size * 0.28 + 0.7`) that DECAY
   replaces, and the dry/wet output form `x + (wet - x) * mix`.
2. **The SDK's credit line for that block** in `resona/blocks.h`: "Room
   reverb — Freeverb by Jezar at Dreampoint (public domain): eight damped
   combs and four all-passes; tunings rescaled from 44.1 kHz to 48 kHz."
   This is the sole basis for the original-Freeverb attribution in
   `blocks/freeverb.h` and in the README Credits; the original Freeverb
   source itself was not consulted.
3. **Resona SDK pinned `reverb.h`** (the plate block), for its `set_decay`
   convention only: converting a decay time in seconds to per-delay-line
   feedback gains with `g = 2^(-9.96578428 * L / (t * rate))`, adapted here
   per comb at 48 kHz. This is the common DECAY convention across this
   workspace's reverb effects.
4. **This workspace's earlier `eq1/blocks/liteverb.h`** — the all-pass helper
   form used here (`w = x + g*d`, return `d - g*w`, an all-pass of the same
   family as the Room block's APF but not its exact equation), and the
   practice of compensating a reduced comb count with feed/wet trims.
5. **Render measurements** made while verifying this effect (peak/RMS at
   Mix 100 %), used to set the final wet trim (see below).

### How the final algorithm was arrived at

Starting from the SDK Room block, the changes made for this effect were:

- **Halved the tank:** 4 of its 8 combs remain (every other tuning in the
  Room list: 1215, 1390, 1548, 1695 samples, chosen to keep the tunings
  spread), and 2 of its 4 series all-passes (605 and 371 samples). Mono only;
  the SDK block is mono too.
- **DECAY in seconds instead of room size:** per-comb feedback from the
  60 dB decay-time formula (reference 3), replacing the Room block's single
  `size * 0.28 + 0.7` feedback. At the 2.2 s default this gives feedbacks of
  roughly 0.90–0.92, comparable to the Room block's mid-size setting.
- **DAMPING** keeps the Room block's damping law, plus the family rule that
  0 bypasses the damping filters entirely.
- **DIFFUSION and PRE-DELAY are additions** (family-common controls):
  DIFFUSION scales the two all-pass coefficients from the Room block's 0.5
  (`g = 0.5 * pct`, bypassed at 0); PRE-DELAY is a plain 80 ms input delay
  line shared by the design, bypassed at 0.
- **Level trims, tuned by measurement:** comb feed was doubled from the
  Room block's 0.015 to 0.03 to compensate for half the combs, keeping the
  Room block's wet scale of x3 initially. The first Mix-100 % render peaked
  at -16.9 dBFS, so the wet trim was raised x3 -> x12; the same render then
  peaked at -4.9 dBFS with RMS close to the dry signal, matching the wet
  levels of the sibling reverb effects.

What remains from the SDK Room block / original Freeverb design, unchanged
in kind: the parallel damped-comb topology, the tuning constants (subset,
48 kHz values), the damping law and coefficient, the series all-pass
after the combs, and the dry/wet output form. Everything else — the
reduction to 4+2, the seconds-based decay, the diffusion/pre-delay controls,
the bypass-at-zero behaviour and the final trims — is this project's own
adaptation, made for the common-control family of reverb effects.
