// dsp.cpp: the algorithm of delay1, built from blocks.
//
// dsp_process() runs the blocks in signal order: each `const float x_out = d.x.process(...)`
// is one block, and its inputs are the values computed above it. Change a call, add your
// own maths between them, or write a new block in blocks/. No malloc, no new, no C library
// math (use <resona/math.h>), and no waiting.
#include "dsp.h"

#include <resona/math.h>

void dsp_init(Dsp &d)
{
    d.gain1.init();
}

void dsp_reset(Dsp &d)
{
    d.gain1.reset();
}

void dsp_param(Dsp &d, uint32_t index, float value)
{
    switch (index) {
    case P_GAIN1_LEVEL:
        d.gain1.set_level(value);
        break;
    default:
        (void)d;
        (void)value;
        break;
    }
}

void dsp_process(Dsp &d, const float *in, float *out, uint32_t frames)
{
    for (uint32_t i = 0; i < frames; ++i) {
        const float input_out = in[i];  // Input
        const float gain1_out = d.gain1.process(input_out);  // Gain
        out[i] = gain1_out;  // Output
    }
}
