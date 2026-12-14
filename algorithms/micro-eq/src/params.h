// params.h: the parameters of Micro EQ, in one place.
//
// Five fixed bands with the frequencies and ranges of the box's built-in
// Global EQ (100, 250, 630, 1.6K, 4K; +/-15 dB in 0.5 dB steps), plus the
// output level (+/-12 dB in 0.5 dB steps), as ordinary knobs instead of the
// Global Eq page's sliders. The screen grows a knob for each parameter, the
// host and the Lab app show it as a control, and dsp_param() in dsp.cpp is
// called whenever it changes.
#ifndef PARAMS_H
#define PARAMS_H

#include <stdint.h>

#include <resona/module.h>

// One name per parameter, in the order of kParams. Keep P_COUNT last.
enum Param : uint32_t {
    P_B100,
    P_B250,
    P_B630,
    P_B1K6,
    P_B4K,
    P_LEVEL,
    P_COUNT,
};

// name (12 characters at most), minimum, maximum, default, unit
const resona_param kParams[P_COUNT] = {
    {"100 HZ", -15.0f, 15.0f, 0.0f, "dB"},
    {"250 HZ", -15.0f, 15.0f, 0.0f, "dB"},
    {"630 HZ", -15.0f, 15.0f, 0.0f, "dB"},
    {"1.6K HZ", -15.0f, 15.0f, 0.0f, "dB"},
    {"4K HZ", -15.0f, 15.0f, 0.0f, "dB"},
    {"LEVEL", -12.0f, 12.0f, 0.0f, "dB"},
};

// Movement details for the host's own parameter page: every control moves
// in 0.5 dB steps, like the Global EQ's half-dB steps.
const resona_param_ext kParamExts[P_COUNT] = {
    {RESONA_PARAM_STEPPED, 0.5f, 0u, nullptr},
    {RESONA_PARAM_STEPPED, 0.5f, 0u, nullptr},
    {RESONA_PARAM_STEPPED, 0.5f, 0u, nullptr},
    {RESONA_PARAM_STEPPED, 0.5f, 0u, nullptr},
    {RESONA_PARAM_STEPPED, 0.5f, 0u, nullptr},
    {RESONA_PARAM_STEPPED, 0.5f, 0u, nullptr},
};

#endif
