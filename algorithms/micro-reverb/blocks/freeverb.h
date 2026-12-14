/*@block
 * kind      freeverb
 * title     Mini Freeverb
 * short     FRBV
 * category  Time
 * legacy    no
 * summary   A reduced Freeverb (Jezar): four of its eight damped combs in
 *           parallel into two of its series all-passes, at the full 48 kHz
 *           rate. Bright and roomy for roughly half the full Freeverb's cost.
 *
 * in        in audio
 * out       out audio
 *
 * param     mix "Mix" MIX % 0 100 30 expose set_mix
 * param     decay "Decay" DECAY s 0.2 10 2.2 expose set_decay
 * param     damp "Damping" DAMP % 0 100 40 expose set_damping
 * param     diffusion "Diffusion" DIFF % 0 100 70 expose set_diffusion
 * param     predelay "Pre-delay" PRE ms 0 80 0 expose set_predelay
 *
 * type      FreeVerb
 * state     4*(3840 + 1215 + 1390 + 1548 + 1695 + 605 + 371) + 112
 */
#ifndef RESONA_BLOCK_FREEVERB_H
#define RESONA_BLOCK_FREEVERB_H

#include "resona/blocks/common.h"

namespace resona {
namespace blocks {

/* Mini Freeverb: four damped feedback combs (every other Freeverb tuning at
 * 48 kHz) in parallel into two series all-passes (Freeverb's first and third,
 * coefficient 0.5 scaled by DIFFUSION). DAMPING 0 bypasses the comb damping
 * filters, DIFFUSION 0 bypasses both series all-passes, PRE-DELAY 0 bypasses
 * the delay line; in each case the bypassed processing costs nothing. DECAY
 * sets each comb's feedback from a 60 dB decay time, as in the other verbs
 * here, rather than Freeverb's own size scaling. */
/* Attribution: Freeverb by Jezar at Dreampoint (public domain); tunings as
 * rescaled to 48 kHz in the Resona SDK Room block (resona/blocks/room.h,
 * GPL-3.0). This is a reduced four-comb/two-allpass subset of that design,
 * with DECAY mapped to a 60 dB decay time instead of Freeverb's size
 * scaling.
 */
struct FreeVerb {
    static constexpr uint32_t PD = 3840u;  /* pre-delay: 80 ms at 48 kHz */
    static constexpr uint32_t C0 = 1215u, C1 = 1390u, C2 = 1548u, C3 = 1695u;
    static constexpr uint32_t A0 = 605u, A1 = 371u;

    float pd[PD];
    float c0[C0], c1[C1], c2[C2], c3[C3];
    float a0[A0], a1[A1];
    uint32_t pdi, ci[4], ai[2];
    float store[4];
    float fb[4];
    float damp1, damp2, diff_gain, mix;
    uint32_t predelay;
    bool damp_on, diff_on;

    void clear()
    {
        for (uint32_t i = 0; i < PD; ++i) pd[i] = 0.0f;
        for (uint32_t i = 0; i < C0; ++i) c0[i] = 0.0f;
        for (uint32_t i = 0; i < C1; ++i) c1[i] = 0.0f;
        for (uint32_t i = 0; i < C2; ++i) c2[i] = 0.0f;
        for (uint32_t i = 0; i < C3; ++i) c3[i] = 0.0f;
        for (uint32_t i = 0; i < A0; ++i) a0[i] = 0.0f;
        for (uint32_t i = 0; i < A1; ++i) a1[i] = 0.0f;
        pdi = 0u;
        for (uint32_t i = 0; i < 2; ++i) ai[i] = 0u;
        for (uint32_t i = 0; i < 4; ++i) { ci[i] = 0u; store[i] = 0.0f; }
    }
    void init()
    {
        clear();
        set_decay(2.2f);
        set_damping(40.0f);
        set_diffusion(70.0f);
        predelay = 0u;
        mix = 0.3f;
    }
    void reset() { clear(); }

    void set_decay(float seconds)
    {
        const float t = clampf(seconds, 0.1f, 20.0f);
        const float k = -9.96578428f / (t * kRate);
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
        diff_gain = d * 0.5f;
    }
    void set_predelay(float ms)
    {
        predelay = (uint32_t)clampf(ms * (kRate * 0.001f), 0.0f, (float)PD);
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

    float process(float x)
    {
        const float in = pre_delay(x) * 0.03f;
        float s = comb(c0, C0, ci[0], store[0], in, fb[0]);
        s += comb(c1, C1, ci[1], store[1], in, fb[1]);
        s += comb(c2, C2, ci[2], store[2], in, fb[2]);
        s += comb(c3, C3, ci[3], store[3], in, fb[3]);
        if (diff_on) {
            s = allpass(a0, A0, ai[0], s, diff_gain);
            s = allpass(a1, A1, ai[1], s, diff_gain);
        }
        const float wet = s * 12.0f;  /* trim: 4 combs, not 8, so x4 the full Freeverb's wet scale */
        return x + (wet - x) * mix;
    }
};

}  // namespace blocks
}  // namespace resona

#endif /* RESONA_BLOCK_FREEVERB_H */
