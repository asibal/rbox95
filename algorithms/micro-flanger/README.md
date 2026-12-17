# Micro Flanger

A swept comb filter with feedback.

This is the Resona SDK **Flanger** block (`resona/blocks/flanger.h`) built as a standalone effect pack for the Resona Box: install it, put it in a preset, and play.

## How to use it

1. Install it on your Resona Box (`resona-lab pack build`, then import it into a preset slot).
2. Play, and turn the knobs.
## Controls

| Control | What it does |
| --- | --- |
| Rate | 0.05..5 Hz, default 0.3 |
| Depth | 0..100 %, default 70 |
| Feedback | -90..90 %, default 40 |
| Mix | 0..100 %, default 50 |

## Changes

- 0.1.0: First version (SDK flanger block as a standalone effect, from `effect_template`).
