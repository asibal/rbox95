# Micro EQ

Lightweight clean EQ effect meant to be used inside RBOX95 Multi FX Box App for the Resona Box. Based on the built in Global EQ.

A five-band EQ with the same bands, ranges and output level as the Resona
Box's built-in Global EQ.

## Controls

| Control | What it does | Range |
| --- | --- | --- |
| 100 HZ | Low band: weight and boom | −15 to +15 dB |
| 250 HZ | Low-mid: body and mud | −15 to +15 dB |
| 630 HZ | Mid: honk and nasal tones | −15 to +15 dB |
| 1.6K HZ | Upper mid: presence and cut | −15 to +15 dB |
| 4K HZ | Top band: brightness and harshness | −15 to +15 dB |
| LEVEL | Output level after the bands | −12 to +12 dB |

All controls default to 0 dB and move in 0.5 dB steps, like the Global EQ's
half-dB steps.

## Changes

- 0.3.1: Parameter change values are clamped to the declared range.
- 0.3.0: Custom screen removed; the host/RBOX95 generic parameter page is used. DSP unchanged.
- 0.2.0: Version aligned with the other bundled Micro effects; no DSP change.
- 0.1.0: First version.