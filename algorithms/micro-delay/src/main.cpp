#include <resona/module.h>
#include <resona/math.h>
#include <stdint.h>

namespace {

constexpr uint32_t kMaxDelaySamples = 16384U; /* ~341 ms at 48 kHz (64 KiB) */

enum ParamId {
    PARAM_TIME = 0,
    PARAM_FEEDBACK = 1,
    PARAM_MIX = 2,
    PARAM_COUNT = 3
};

struct DelayDsp {
    float buffer[kMaxDelaySamples];
    uint32_t write_idx;
    float sample_rate;
    float time_ms;
    float feedback;
    float mix;
};

static const resona_param kParams[PARAM_COUNT] = {
    { "TIME",     10.0f,  340.0f, 150.0f, "ms" },
    { "FEEDBACK",  0.0f,   95.0f,  35.0f, "%"  },
    { "MIX",       0.0f,  100.0f,  30.0f, "%"  },
};

/* TIME moves in whole milliseconds; the percents in whole percent. */
static const resona_param_ext kParamsExt[PARAM_COUNT] = {
    { RESONA_PARAM_STEPPED, 1.0f, 0, nullptr },
    { RESONA_PARAM_STEPPED, 1.0f, 0, nullptr },
    { RESONA_PARAM_STEPPED, 1.0f, 0, nullptr },
};

static void delay_init(void *state, const resona_host *host) {
    auto *d = static_cast<DelayDsp *>(state);
    for (uint32_t i = 0; i < kMaxDelaySamples; ++i) {
        d->buffer[i] = 0.0f;
    }
    d->write_idx = 0;
    d->sample_rate = (host && host->sample_rate > 0u) ? static_cast<float>(host->sample_rate) : 48000.0f;
    d->time_ms = kParams[PARAM_TIME].def;
    d->feedback = kParams[PARAM_FEEDBACK].def * 0.01f;
    d->mix = kParams[PARAM_MIX].def * 0.01f;
}

static void delay_reset(void *state) {
    auto *d = static_cast<DelayDsp *>(state);
    for (uint32_t i = 0; i < kMaxDelaySamples; ++i) {
        d->buffer[i] = 0.0f;
    }
    d->write_idx = 0;
}

static void delay_set_param(void *state, uint32_t id, float value) {
    auto *d = static_cast<DelayDsp *>(state);
    switch (id) {
    case PARAM_TIME:
        if (value < kParams[PARAM_TIME].min) value = kParams[PARAM_TIME].min;
        if (value > kParams[PARAM_TIME].max) value = kParams[PARAM_TIME].max;
        value = static_cast<float>(static_cast<int32_t>(value + 0.5f)); /* whole ms only */
        if (value > kParams[PARAM_TIME].max) value = kParams[PARAM_TIME].max;
        d->time_ms = value;
        break;
    case PARAM_FEEDBACK:
        if (value < kParams[PARAM_FEEDBACK].min) value = kParams[PARAM_FEEDBACK].min;
        if (value > kParams[PARAM_FEEDBACK].max) value = kParams[PARAM_FEEDBACK].max;
        d->feedback = value * 0.01f;
        break;
    case PARAM_MIX:
        if (value < kParams[PARAM_MIX].min) value = kParams[PARAM_MIX].min;
        if (value > kParams[PARAM_MIX].max) value = kParams[PARAM_MIX].max;
        d->mix = value * 0.01f;
        break;
    default:
        break;
    }
}

static void delay_process(void *state, const float *const *in, float *const *out, uint32_t frames) {
    auto *d = static_cast<DelayDsp *>(state);
    const float *in0 = in[0];
    float *out0 = out[0];
    float delay_samples = d->time_ms * 0.001f * d->sample_rate;
    if (delay_samples < 1.0f) delay_samples = 1.0f;
    if (delay_samples > static_cast<float>(kMaxDelaySamples - 2U)) {
        delay_samples = static_cast<float>(kMaxDelaySamples - 2U);
    }

    uint32_t int_delay = static_cast<uint32_t>(delay_samples);
    float frac = delay_samples - static_cast<float>(int_delay);
    float fb = d->feedback;
    float wet_mix = d->mix;
    float dry_mix = 1.0f - wet_mix;

    for (uint32_t i = 0; i < frames; ++i) {
        uint32_t r0 = (d->write_idx + kMaxDelaySamples - int_delay) % kMaxDelaySamples;
        uint32_t r1 = (r0 + kMaxDelaySamples - 1U) % kMaxDelaySamples;
        float delayed = d->buffer[r0] + frac * (d->buffer[r1] - d->buffer[r0]);

        float x = in0[i];
        float next = x + delayed * fb;
        if (!(next >= -1e30f && next <= 1e30f)) next = 0.0f;
        d->buffer[d->write_idx] = next;
        d->write_idx = (d->write_idx + 1U) % kMaxDelaySamples;

        out0[i] = x * dry_mix + delayed * wet_mix;
    }
}

static float delay_get_param(const void *state, uint32_t id) {
    const auto *d = static_cast<const DelayDsp *>(state);
    switch (id) {
    case PARAM_TIME:
        return d->time_ms;
    case PARAM_FEEDBACK:
        return d->feedback * 100.0f;
    case PARAM_MIX:
        return d->mix * 100.0f;
    default:
        return 0.0f;
    }
}

} // namespace

static const resona_module kModule = {
    RESONA_MODULE_ABI,
    sizeof(resona_module),
    "org.tonio.rbox95.fx.delay",
    "Micro Delay",
    "0.2.0",
    RESONA_LAYOUT_MONO,
    RESONA_RATE_48000,
    sizeof(DelayDsp),
    PARAM_COUNT,
    kParams,
    kParamsExt,
    delay_init,
    delay_reset,
    delay_set_param,
    delay_process,
    nullptr,
    nullptr,
    delay_get_param,
    nullptr,
    nullptr,
    0,
    nullptr
};

extern "C" RESONA_EXPORT const resona_module *resona_module_get(void) {
    return &kModule;
}
