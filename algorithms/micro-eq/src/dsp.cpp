// dsp.cpp: the algorithm of EQ, built from blocks.
//
// A cascade of five EqBand bells at the built-in Global EQ's frequencies
// (100, 250, 630, 1.6K, 4K Hz), each set only by its gain knob, followed by
// the output level. Coefficients are worked out in set_param()/init() (the
// EqBand setters design on the spot), never per sample. No malloc, no new,
// no C library math (use <resona/math.h>), and no waiting.
#include "dsp.h"

#include <resona/math.h>

void dsp_init(Dsp &d)
{
    // Fixed design per band: centre frequency and bell shape; the gain comes
    // from the parameters (dsp_param is called with the defaults at start).
    // Q stays at the block's default of 1.
    d.band100.init();
    d.band100.set_freq(100.0f);
    d.band250.init();
    d.band250.set_freq(250.0f);
    d.band630.init();
    d.band630.set_freq(630.0f);
    d.band1k6.init();
    d.band1k6.set_freq(1600.0f);
    d.band4k.init();
    d.band4k.set_freq(4000.0f);
    d.output.init();
}

void dsp_reset(Dsp &d)
{
    d.band100.reset();
    d.band250.reset();
    d.band630.reset();
    d.band1k6.reset();
    d.band4k.reset();
    d.output.reset();
}

void dsp_param(Dsp &d, uint32_t index, float value)
{
    switch (index) {
    case P_B100:
        d.band100.set_gain(value);
        break;
    case P_B250:
        d.band250.set_gain(value);
        break;
    case P_B630:
        d.band630.set_gain(value);
        break;
    case P_B1K6:
        d.band1k6.set_gain(value);
        break;
    case P_B4K:
        d.band4k.set_gain(value);
        break;
    case P_LEVEL:
        d.output.set_level(value);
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
        float x = in[i];
        x = d.band100.process(x);
        x = d.band250.process(x);
        x = d.band630.process(x);
        x = d.band1k6.process(x);
        x = d.band4k.process(x);
        out[i] = d.output.process(x);
    }
}
