// main.cpp: the glue between the module interface and your code. You rarely change it.
//
//   dsp.cpp    the algorithm: dsp_init, dsp_param, dsp_process
//   params.h   the parameters
#include <resona/math.h>
#include <resona/module.h>
#include <resona/parameters.h>
#include <resona/ui.h>

#include "dsp.h"

namespace {

struct State {
    Dsp dsp;
    resona_parameter_inbox changes;
    float values[P_COUNT];
};

void init(void *s, const resona_host *)
{
    State *st = static_cast<State *>(s);
    st->changes = {};
    dsp_init(st->dsp);
    for (uint32_t i = 0; i < P_COUNT; ++i) {
        st->values[i] = kParams[i].def;
        dsp_param(st->dsp, i, kParams[i].def);
    }
}

void reset(void *s)
{
    dsp_reset(static_cast<State *>(s)->dsp);
}

void set_param(void *s, uint32_t index, float value)
{
    State *st = static_cast<State *>(s);
    if (index < P_COUNT) {
        float v = value;
        if (v < kParams[index].min) v = kParams[index].min;
        if (v > kParams[index].max) v = kParams[index].max;
        st->values[index] = v;
        resona_parameter_publish(&st->changes, index, v);
    }
}

void process(void *s, const float *const *inputs, float *const *outputs, uint32_t frames)
{
    const float *in = inputs[0];   // mono: one channel
    float *out = outputs[0];
    State *st = static_cast<State *>(s);
    float values[12];
    const uint32_t pending = resona_parameter_consume(&st->changes, values);
    for (uint32_t i=0; i<P_COUNT; ++i)
        if (pending & (1u<<i)) dsp_param(st->dsp, i, values[i]);
    dsp_process(st->dsp, in, out, frames);
}

float get_param(const void *s, uint32_t index)
{
    const State *st = static_cast<const State *>(s);
    return index < (uint32_t)P_COUNT ? st->values[index] : 0.0f;
}

const resona_module kModule = {
    RESONA_MODULE_ABI, sizeof(resona_module),
    "org.tonio.rbox95.fx.flanger", "Micro Flanger", "0.3.1",
    RESONA_LAYOUT_MONO, RESONA_RATE_48000,
    sizeof(State), P_COUNT, kParams, kExt,
    init, reset, set_param, process, nullptr, nullptr, get_param,
};

}  // namespace

extern "C" RESONA_EXPORT const resona_module *resona_module_get(void)
{
    return &kModule;
}
