# Micro Chorus

Lightweight chorus meant to be used inside RBOX95 Multi FX Box App for the Resona Box. Two detuned, slowly moving copies of the signal.

## How to use it

Set RATE to how fast the copies sweep, DEPTH to how far they detune, and
MIX to blend the chorused signal with your dry sound.

## Controls

| Control | Range | Default |
| --- | --- | --- |
| RATE | 0.05–5 Hz, log taper | 0.8 Hz |
| DEPTH | 0–100 %, in 1 % steps | 50 % |
| MIX | 0–100 %, in 1 % steps | 50 % |

## Changes

- 0.3.1: Parameter change values are clamped to the declared range.
- 0.3.0: Custom screen removed; the host/RBOX95 generic parameter page is used. DSP unchanged.
- 0.2.0: Rate knob is now logarithmic; percent controls move in 1 % steps.
- 0.1.0: First version.
