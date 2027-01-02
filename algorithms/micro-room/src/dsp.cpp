// dsp.cpp: the algorithm of Micro Room, built from one block.
//
// The block (blocks/schroeder.h) is a wet-only reverb core with the common
// controls: MIX blends its tail with the dry input, DECAY is a 60 dB decay
// time in seconds, and DAMPING / DIFFUSION / MOD / PRE-DELAY each disable
// their processing completely at 0 (see the block header). Coefficients are
// worked out in the block's setters, never per sample. No malloc, no new, no
// C library math (use <resona/math.h>), and no waiting.
#include "dsp.h"

#include <resona/math.h>

void dsp_init(Dsp &d)
{
    d.verb.init();
}

void dsp_reset(Dsp &d)
{
    d.verb.reset();
}

void dsp_param(Dsp &d, uint32_t index, float value)
{
    switch (index) {
    case P_MIX:
        d.verb.set_mix(value);
        break;
    case P_DECAY:
        d.verb.set_decay(value);
        break;
    case P_DAMPING:
        d.verb.set_damping(value);
        break;
    case P_DIFFUSION:
        d.verb.set_diffusion(value);
        break;
    case P_PREDELAY:
        d.verb.set_predelay(value);
        break;
    default:
        break;
    }
}

void dsp_process(Dsp &d, const float *in, float *out, uint32_t frames)
{
    for (uint32_t i = 0; i < frames; ++i) {
        out[i] = d.verb.process(in[i]);
    }
}
