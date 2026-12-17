// dsp.h: what your algorithm remembers, and the entry points main.cpp calls.
#ifndef DSP_H
#define DSP_H

#include <stdint.h>

#include "params.h"
#include "blocks/eq.h"
#include "blocks/gain.h"

// Everything the algorithm keeps between calls lives here: one fixed-frequency
// EqBand per Global EQ band, then the output gain. A block is a struct in
// blocks/; open its file to read or change it.
struct Dsp {
    resona::blocks::EqBand band100;   // 100 Hz bell
    resona::blocks::EqBand band250;   // 250 Hz bell
    resona::blocks::EqBand band630;   // 630 Hz bell
    resona::blocks::EqBand band1k6;   // 1.6 kHz bell
    resona::blocks::EqBand band4k;    // 4 kHz bell
    resona::blocks::Gain output;      // LEVEL
};

void dsp_init(Dsp &d);                                  // once, when the module loads
void dsp_reset(Dsp &d);                                 // clear the signal history, keep the settings
void dsp_param(Dsp &d, uint32_t index, float value);    // a parameter changed (also once at start)
void dsp_process(Dsp &d, const float *in, float *out, uint32_t frames);

#endif
