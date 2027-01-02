// params.h: the parameters of Micro Room, in one place.
//
// Common reverb controls (MIX, DECAY, DAMPING, DIFFUSION, PRE-DELAY, MOD where
// the algorithm has a use for it), named the same way across the reverb
// effects so a setting learned on one carries to another. To add one: put a
// name in the enum and a line in kParams, in the same order.
#ifndef PARAMS_H
#define PARAMS_H

#include <stdint.h>

#include <resona/module.h>

// One name per parameter, in the order of kParams. Keep P_COUNT last.
enum Param : uint32_t {
    P_MIX,
    P_DECAY,
    P_DAMPING,
    P_DIFFUSION,
    P_PREDELAY,
    P_COUNT,
};

// name (12 characters at most), minimum, maximum, default, unit
const resona_param kParams[P_COUNT] = {
    {"MIX", 0.0f, 100.0f, 18.0f, "%"},
    {"DECAY", 0.2f, 10.0f, 1.5f, "s"},
    {"DAMPING", 0.0f, 100.0f, 80.0f, "%"},
    {"DIFFUSION", 0.0f, 100.0f, 35.0f, "%"},
    {"PRE-DELAY", 0.0f, 80.0f, 3.0f, "ms"},
};

// Movement details for the host's own parameter page, the device encoders and the web
// editor: DECAY is on a log scale and moves in 0.1 s steps; PRE-DELAY moves in whole
// milliseconds.
const resona_param_ext kExt[P_COUNT] = {
    {RESONA_PARAM_STEPPED, 1.0f, 0, nullptr},
    {RESONA_PARAM_LOG | RESONA_PARAM_STEPPED, 0.1f, 0, nullptr},
    {RESONA_PARAM_STEPPED, 1.0f, 0, nullptr},
    {RESONA_PARAM_STEPPED, 1.0f, 0, nullptr},
    {RESONA_PARAM_STEPPED, 1.0f, 0, nullptr},
};

#endif
