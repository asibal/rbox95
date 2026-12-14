// dsp.h: what your algorithm remembers, and the entry points main.cpp calls.
#ifndef DSP_H
#define DSP_H

#include <stdint.h>

#include "params.h"
#include "blocks/gain.h"
namespace resona { namespace blocks {
template<class Base> struct LabMod_gain : Base {
float labmod_level_depth = 100.0f; void set_labmod_level_depth(float v) { labmod_level_depth=v; }
float labmod_level_min = -60.0f; void set_labmod_level_min(float v) { labmod_level_min=v; }
float labmod_level_max = 24.0f; void set_labmod_level_max(float v) { labmod_level_max=v; }
float labmod_level_anchor = 0.0f; void set_labmod_level_anchor(float v) { labmod_level_anchor=v; }
float labmod_level_span = 84.0f; void set_labmod_level_span(float v) { labmod_level_span=v; }
float labmod_level_base = 0.0f;
void set_level(float v) { labmod_level_base=v; Base::set_level(v); }
unsigned labmod_level_tick=0;
void apply_labmod_level(float cv) { if ((labmod_level_tick++ & 15u)==0u) {
cv = cv==cv ? (cv < -1.f ? -1.f : (cv > 1.f ? 1.f : cv)) : 0.f;
const float offset=labmod_level_anchor<0.5f ? 0.f : (labmod_level_anchor<1.5f ? 1.f : -1.f);
float v=labmod_level_base + (cv+offset)*labmod_level_span*0.5f*(labmod_level_depth*0.01f);
v=v < -60.0f ? -60.0f : (v > 24.0f ? 24.0f : v); Base::set_level(v); } }
void init() { Base::init(); labmod_level_tick=0; labmod_level_base=0.0f; } void reset() { Base::reset(); labmod_level_tick=0; }
};
}}

// Everything the algorithm keeps between calls lives here: one member per block. A block is a
// struct in blocks/; open its file to read or change it.
struct Dsp {
    resona::blocks::Gain gain1;   // GAIN 1
};

void dsp_init(Dsp &d);                                  // once, when the module loads
void dsp_reset(Dsp &d);                                 // clear the signal history, keep the settings
void dsp_param(Dsp &d, uint32_t index, float value);    // a parameter changed (also once at start)
void dsp_process(Dsp &d, const float *in, float *out, uint32_t frames);

#endif
