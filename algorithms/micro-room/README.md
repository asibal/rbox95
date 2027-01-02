# Micro Room

Lightweight reverb meant to be used inside RBOX95 Multi FX Box App for the Resona Box. Schroeder's classic reverb design — input diffusers into four damped combs into two series all-passes — running at 24 kHz internally. It sounds darker and smoother than the full-rate version, and costs about half as much to run.

## How to use it

**MIX** blends the reverb in: 0 % is dry, 100 % is the reverb tail only, and
around 18 % is a good starting point. **DECAY** sets how long the tail rings and **DAMPING** how quickly its top end dies away — turn Damping up for a softer, darker tail. **DIFFUSION** controls how smeared the start of the tail is: higher melts the attack into the tail. **PRE-DELAY** pushes the start of the tail back a little, which keeps fast playing clear. The half-rate core also keeps the very top end soft, so it sits behind the dry sound rather than on top of it.

## Controls

| Control | Range | Default |
| --- | --- | --- |
| MIX | 0–100 %, in 1 % steps | 18 % |
| DECAY | 0.2–10 s, log taper, 0.1 s steps | 1.5 s |
| DAMPING | 0–100 %, in 1 % steps | 80 % |
| DIFFUSION | 0–100 %, in 1 % steps | 35 % |
| PRE-DELAY | 0–80 ms, in 1 ms steps | 3 ms |

A value of 0 for DAMPING or DIFFUSION switches that processing off entirely (no filters or diffusers run), and PRE-DELAY 0 is immediate.

## Credits

Based on Manfred Schroeder's classic comb-and-allpass reverb design (1962), with comb tunings from Jezar's public-domain Freeverb. The low internal sample rate is original to this effect and keeps it cheap to run.

## Changes

- 0.3.2: Version bump for bundle update testing; no functional change.
- 0.3.3: Version bump for bundled old-version cleanup testing; no functional change.
- 0.3.4: Version bump; no functional change.
- 0.3.1: Internal block defaults match the shipped defaults; parameter change values are clamped to the declared range.
- 0.3.0: Defaults retuned (Mix 18 %, Decay 1.5 s, Damping 80 %, Diffusion 35 %, Pre-Delay 3 ms).
- 0.2.0: Percent controls now move in 1 % steps; now ships bundled with RBOX95.
- 0.1.0: First version.
