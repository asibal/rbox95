# Micro Tremolo

Lightweight tremolo meant to be used inside RBOX95 Multi FX Box App for the Resona Box. Moves the level up and down. Its own LFO, or the mod input.

## How to use it

Set RATE to how fast the level pulses and DEPTH to how strong the pulsing
is (100 % is full on/off tremolo).

## Controls

| Control | Range | Default |
| --- | --- | --- |
| RATE | 0.1–20 Hz, log taper | 5 Hz |
| DEPTH | 0–100 %, in 1 % steps | 50 % |

## Changes

- 0.3.1: Parameter change values are clamped to the declared range.
- 0.3.0: Custom screen removed; the host/RBOX95 generic parameter page is used. DSP unchanged.
- 0.2.0: Rate knob is now logarithmic; percent controls move in 1 % steps.
- 0.1.0: First version.
