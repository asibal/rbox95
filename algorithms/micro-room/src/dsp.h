// dsp.h: what your algorithm remembers, and the entry points main.cpp calls.
#ifndef DSP_H
#define DSP_H

#include <stdint.h>

#include "params.h"
#include "blocks/schroeder.h"

// Everything the algorithm keeps between calls lives here: the reverb block
// (see blocks/schroeder.h for the algorithm, its bypass rules and its state).
struct Dsp {
    resona::blocks::SchroederVerb verb;
};

void dsp_init(Dsp &d);                                  // once, when the module loads
void dsp_reset(Dsp &d);                                 // clear the signal history, keep the settings
void dsp_param(Dsp &d, uint32_t index, float value);    // a parameter changed (also once at start)
void dsp_process(Dsp &d, const float *in, float *out, uint32_t frames);

#endif
