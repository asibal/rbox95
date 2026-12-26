// params.h: the parameters of Micro Flanger, in one place.
//
// One knob per parameter of the SDK block (plus any noted below), in the
// same order as the block's own parameter list. The screen grows a knob
// for it, the host and the Lab app show it as a control, and dsp_param()
// in dsp.cpp is called whenever it changes. A module can have up to 12.
#ifndef PARAMS_H
#define PARAMS_H

#include <stdint.h>

#include <resona/module.h>

// One name per parameter, in the order of kParams. Keep P_COUNT last.
enum Param : uint32_t {
    P_RATE,
    P_DEPTH,
    P_FEEDBACK,
    P_MIX,
    P_COUNT,
};

// name (12 characters at most), minimum, maximum, default, unit
const resona_param kParams[P_COUNT] = {
    {"RATE", 0.05f, 5.0f, 0.3f, "Hz"},
    {"DEPTH", 0.0f, 100.0f, 70.0f, "%"},
    {"FEEDBACK", -90.0f, 90.0f, 40.0f, "%"},
    {"MIX", 0.0f, 100.0f, 50.0f, "%"},
};

const resona_param_ext kExt[P_COUNT] = {
    {RESONA_PARAM_LOG, 0.0f, 0, nullptr},
    {RESONA_PARAM_STEPPED, 1.0f, 0, nullptr},
    {RESONA_PARAM_STEPPED, 1.0f, 0, nullptr},
    {RESONA_PARAM_STEPPED, 1.0f, 0, nullptr},
};

#endif
