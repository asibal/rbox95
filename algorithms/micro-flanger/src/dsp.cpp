// dsp.cpp: the algorithm of flanger, built from the SDK flanger block.
//
// dsp_process() runs the block once per sample. Coefficients are worked out in
// dsp_param()/dsp_init(), never per sample. No malloc, no new, no C library math
// (use <resona/math.h>), and no waiting.
#include "dsp.h"

#include <resona/math.h>

void dsp_init(Dsp &d)
{
    d.fx.init();
}

void dsp_reset(Dsp &d)
{
    d.fx.reset();
}

void dsp_param(Dsp &d, uint32_t index, float value)
{
    switch (index) {
    case P_RATE:
        d.fx.set_rate(value);
        break;
    case P_DEPTH:
        d.fx.set_depth(value);
        break;
    case P_FEEDBACK:
        d.fx.set_feedback(value);
        break;
    case P_MIX:
        d.fx.set_mix(value);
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
        const float x = in[i];
        out[i] = d.fx.process(x);
    }
}
