// params.h: the parameters of Micro Gain, in one place.
//
// To add one: put a name in the enum and a line in kParams, in the same order. The screen
// grows a knob for it, the host and the Lab app show it as a control, and dsp_param() in
// dsp.cpp is called whenever it changes. A module can have up to 12.
#ifndef PARAMS_H
#define PARAMS_H

#include <stdint.h>

#include <resona/module.h>

// One name per parameter, in the order of kParams. Keep P_COUNT last.
enum Param : uint32_t {
    P_GAIN,
    P_COUNT,
};

// name (12 characters at most), minimum, maximum, default, unit
const resona_param kParams[P_COUNT] = {
    {"GAIN", -60.0f, 24.0f, 0.0f, "dB"},
};

// How the host and the Lab show each parameter: GAIN moves in 0.5 dB steps from its
// minimum. main.cpp passes this table with kParams. Keep the knob step in ui.cpp
// in step with this (0.5f there too).
const resona_param_ext kExt[P_COUNT] = {
    {RESONA_PARAM_STEPPED, 0.5f, 0, nullptr},
};

#endif
