# Micro Reverb

Lightweight reverb meant to be used inside RBOX95 Multi FX Box App for the Resona Box. Based on Freeverb by Jezar at Dreampoint (public domain).

## How to use it

Blend the reverb tail with your dry sound with MIX, set how long it rings
with DECAY, and tame the top end with DAMPING. PRE-DELAY separates the
reverb start from your picking attack.

## Controls

| Control | Range | Default |
| --- | --- | --- |
| MIX | 0–100 %, in 1 % steps | 30 % |
| DECAY | 0.2–10 s, log taper | 2.2 s |
| DAMPING | 0–100 %, in 1 % steps | 40 % |
| DIFFUSION | 0–100 %, in 1 % steps | 70 % |
| PRE-DELAY | 0–80 ms, in 1 ms steps | 0 ms |

## Changes

- 0.3.1: Parameter change values are clamped to the declared range.
- 0.3.0: Custom screen removed; the host/RBOX95 generic parameter page is used. DSP unchanged.
- 0.2.0: Percent controls now move in 1 % steps; documentation completed.
- 0.1.0: First version.
