# Micro Flanger

Lightweight flanger meant to be used inside RBOX95 Multi FX Box App for the Resona Box. A swept comb filter with feedback.

## How to use it

Set RATE to how fast the comb sweeps, DEPTH to how wide it sweeps, and
FEEDBACK for the hollow, resonant edge (negative feedback inverts the
resonance). MIX blends the flanged signal with your dry sound.

## Controls

| Control | Range | Default |
| --- | --- | --- |
| RATE | 0.05–5 Hz, log taper | 0.3 Hz |
| DEPTH | 0–100 %, in 1 % steps | 70 % |
| FEEDBACK | −90–90 %, in 1 % steps | 40 % |
| MIX | 0–100 %, in 1 % steps | 50 % |

## Changes

- 0.3.1: Parameter change values are clamped to the declared range.
- 0.3.0: Custom screen removed; the host/RBOX95 generic parameter page is used. DSP unchanged.
- 0.2.0: Rate knob is now logarithmic; percent controls move in 1 % steps; FDBK renamed to FEEDBACK.
- 0.1.0: First version.
