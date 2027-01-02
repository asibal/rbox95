/*@block
 * kind      schroeder
 * title     Schroeder Reverb 24K
 * short     SCH24
 * category  Time
 * legacy    no
 * summary   Schroeder's classic reverb (two input diffusers, four damped combs
 *           in parallel, two series all-passes) running at half rate, 24 kHz:
 *           pair-averaged input, linearly interpolated output. Darker and
 *           smoother than the full-rate version for half the cost.
 *
 * in        in audio
 * out       out audio
 *
 * param     mix "Mix" MIX % 0 100 18 expose set_mix
 * param     decay "Decay" DECAY s 0.2 10 1.5 expose set_decay
 * param     damp "Damping" DAMP % 0 100 80 expose set_damping
 * param     diffusion "Diffusion" DIFF % 0 100 35 expose set_diffusion
 * param     predelay "Pre-delay" PRE ms 0 80 3 expose set_predelay
 *
 * type      SchroederVerb
 * state     4*(1920 + 113 + 171 + 607 + 647 + 695 + 737 + 303 + 240) + 128
 */
#ifndef RESONA_BLOCK_SCHROEDER_H
#define RESONA_BLOCK_SCHROEDER_H

#include "resona/blocks/common.h"

namespace resona {
namespace blocks {

/* Half-rate Schroeder reverb. Internal rate 24 kHz (every second sample):
 * input is pair-averaged down, the core runs, and the wet signal is linearly
 * interpolated back to 48 kHz. DAMPING 0 bypasses the comb damping filters,
 * DIFFUSION 0 bypasses both input diffusers, PRE-DELAY 0 bypasses the delay
 * line; in each case the bypassed processing costs nothing. */
/* Attribution: Manfred R. Schroeder's comb/allpass reverberator design
 * (Schroeder, "Natural-Sounding Artificial Reverberation", J. Acoust. Soc.
 * Am. 34, 1962). Comb tunings adapted from Jezar's Freeverb (Dreampoint,
 * public domain), as rescaled to 48 kHz in the Resona SDK Room block. The
 * half-rate/quarter-rate decimation and interpolation around the core, and
 * the common-control mappings, are original to this project.
 */
struct SchroederVerb {
    static constexpr uint32_t PD = 1920u;  /* pre-delay buffer: 80 ms at 24 kHz */
    static constexpr uint32_t D0 = 113u, D1 = 171u;
    static constexpr uint32_t C0 = 607u, C1 = 647u, C2 = 695u, C3 = 737u;
    static constexpr uint32_t A0 = 303u, A1 = 240u;
    static constexpr float kRate2 = 24000.0f;  /* internal rate: kRate / 2 */

    float pd[PD];
    float d0[D0], d1[D1];
    float c0[C0], c1[C1], c2[C2], c3[C3];
    float a0[A0], a1[A1];
    uint32_t pdi, di[2], ci[4], ai[2];
    float store[4];
    float fb[4];
    float damp1, damp2, diff_gain, mix;
    uint32_t predelay;
    bool damp_on, diff_on;
    float in_prev, wet_prev, wet_cur;
    uint32_t phase;

    void clear()
    {
        for (uint32_t i = 0; i < PD; ++i) pd[i] = 0.0f;
        for (uint32_t i = 0; i < D0; ++i) d0[i] = 0.0f;
        for (uint32_t i = 0; i < D1; ++i) d1[i] = 0.0f;
        for (uint32_t i = 0; i < C0; ++i) c0[i] = 0.0f;
        for (uint32_t i = 0; i < C1; ++i) c1[i] = 0.0f;
        for (uint32_t i = 0; i < C2; ++i) c2[i] = 0.0f;
        for (uint32_t i = 0; i < C3; ++i) c3[i] = 0.0f;
        for (uint32_t i = 0; i < A0; ++i) a0[i] = 0.0f;
        for (uint32_t i = 0; i < A1; ++i) a1[i] = 0.0f;
        pdi = 0u;
        for (uint32_t i = 0; i < 2; ++i) { di[i] = 0u; ai[i] = 0u; }
        for (uint32_t i = 0; i < 4; ++i) { ci[i] = 0u; store[i] = 0.0f; }
        in_prev = wet_prev = wet_cur = 0.0f;
        phase = 0u;
    }
    void init()
    {
        clear();
        set_decay(1.5f);
        set_damping(80.0f);
        set_diffusion(35.0f);
        set_predelay(3.0f);
        set_mix(18.0f);
    }
    void reset() { clear(); }

    void set_decay(float seconds)
    {
        const float t = clampf(seconds, 0.1f, 20.0f);
        const float k = -9.96578428f / (t * kRate2);
        fb[0] = resona_exp2f(k * (float)C0);
        fb[1] = resona_exp2f(k * (float)C1);
        fb[2] = resona_exp2f(k * (float)C2);
        fb[3] = resona_exp2f(k * (float)C3);
    }
    void set_damping(float percent)
    {
        const float d = clampf(percent * 0.01f, 0.0f, 1.0f);
        damp_on = d > 0.0f;
        damp1 = d * 0.4f;
        damp2 = 1.0f - damp1;
    }
    void set_diffusion(float percent)
    {
        const float d = clampf(percent * 0.01f, 0.0f, 1.0f);
        diff_on = d > 0.0f;
        diff_gain = d * 0.75f;
    }
    void set_predelay(float ms)
    {
        predelay = (uint32_t)clampf(ms * (kRate2 * 0.001f), 0.0f, (float)PD);
    }
    void set_mix(float percent) { mix = clampf(percent * 0.01f, 0.0f, 1.0f); }

    float allpass(float *buf, uint32_t n, uint32_t &i, float x, float g)
    {
        const float d = buf[i];
        const float w = flush(clampf(x + g * d, -8.0f, 8.0f));
        buf[i] = w;
        if (++i >= n) i = 0u;
        return d - g * w;
    }
    float comb(float *buf, uint32_t n, uint32_t &i, float &s, float x, float f)
    {
        const float out = buf[i];
        s = damp_on ? flush(out * damp2 + s * damp1) : out;
        buf[i] = flush(clampf(x + s * f, -4.0f, 4.0f));
        if (++i >= n) i = 0u;
        return out;
    }
    float pre_delay(float x)
    {
        if (predelay == 0u) {
            return x;
        }
        uint32_t r = pdi >= predelay ? pdi - predelay : pdi + PD - predelay;
        const float y = pd[r];
        pd[pdi] = flush(x);
        if (++pdi >= PD) pdi = 0u;
        return y;
    }

    float core(float x)
    {
        float w = pre_delay(x);
        if (diff_on) {
            w = allpass(d0, D0, di[0], w, diff_gain);
            w = allpass(d1, D1, di[1], w, diff_gain);
        }
        const float in = w * 0.25f;
        float s = comb(c0, C0, ci[0], store[0], in, fb[0]);
        s += comb(c1, C1, ci[1], store[1], in, fb[1]);
        s += comb(c2, C2, ci[2], store[2], in, fb[2]);
        s += comb(c3, C3, ci[3], store[3], in, fb[3]);
        s *= 0.30f;
        s = allpass(a0, A0, ai[0], s, 0.5f);
        s = allpass(a1, A1, ai[1], s, 0.5f);
        return s * 4.0f;
    }

    float process(float x)
    {
        float wet;

        if (phase == 0u) {
            const float in = (x + in_prev) * 0.5f;
            in_prev = x;
            wet_prev = wet_cur;
            wet_cur = core(in);
            wet = wet_prev + (wet_cur - wet_prev) * 0.25f;
            phase = 1u;
        } else {
            wet = wet_prev + (wet_cur - wet_prev) * 0.75f;
            phase = 0u;
        }
        return x + (wet - x) * mix;
    }
};

}  // namespace blocks
}  // namespace resona

#endif /* RESONA_BLOCK_SCHROEDER_H */
