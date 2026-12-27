// Copyright (C) 2026 Robert Amstadt
// SPDX-License-Identifier: GPL-3.0-only

// Looperlative Chorus - LV2 plugin, mono in / stereo out.
//
// A single delay line is modulated by a sine LFO. Left and right read it in
// counter-phase, which is where the stereo width comes from - the two outputs
// are never the same signal, so summing them to mono partially cancels the
// effect. That is deliberate.

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <lv2/core/lv2.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define PLUGIN_URI "http://looperlative.com/plugins/chorus"

// Delay line length. The line only ever has to hold BASE + DEPTH_MAX plus a
// sample for the interpolator, but 50 ms is cheap and leaves room to widen the
// sweep later without revisiting the allocation.
static const double BUFFER_SECONDS = 0.05;

static const float BASE_DELAY_SECONDS  = 0.0045f;  // 4.5 ms nominal
static const float DEPTH_MAX_SECONDS   = 0.0025f;  // +/- 2.5 ms at full depth

// Port indices
enum {
    PORT_RATE = 0,
    PORT_DEPTH,
    PORT_MIX,
    PORT_INPUT,
    PORT_OUTPUT_LEFT,
    PORT_OUTPUT_RIGHT
};

typedef struct {
    // Port buffers
    const float* rate;
    const float* depth;
    const float* mix;
    const float* input;
    float* output_left;
    float* output_right;

    // Plugin state
    double sample_rate;
    float phase;
    float* delay_buffer;
    uint32_t buffer_pos;
    uint32_t buffer_size;
} Chorus;

// Read the delay line `delay_samples` behind the write head, linearly
// interpolating between the two samples that straddle the read position.
//
// The read position is the write head MINUS the delay, so a larger delay moves
// the read position backwards. The interpolation weight therefore has to come
// from the fractional part of the read position, not of the delay - those run
// in opposite directions.
static inline float
read_delayed(const Chorus* self, float delay_samples)
{
    const uint32_t size = self->buffer_size;

    // Keep the read position inside the line even if a control value goes out
    // of range: one sample of headroom at each end for the interpolator.
    if (delay_samples < 1.0f) {
        delay_samples = 1.0f;
    } else if (delay_samples > (float)(size - 2)) {
        delay_samples = (float)(size - 2);
    }

    float read_pos = (float)self->buffer_pos - delay_samples;
    if (read_pos < 0.0f) {
        read_pos += (float)size;
    }

    const uint32_t i0 = (uint32_t)read_pos;
    const uint32_t i1 = (i0 + 1) % size;
    const float frac = read_pos - (float)i0;

    return self->delay_buffer[i0] * (1.0f - frac) + self->delay_buffer[i1] * frac;
}

static LV2_Handle
instantiate(const LV2_Descriptor* descriptor,
            double rate,
            const char* bundle_path,
            const LV2_Feature* const* features)
{
    // Parameter names are kept for documentation; this plugin needs no host
    // features and no bundle resources.
    (void)descriptor;
    (void)bundle_path;
    (void)features;

    Chorus* self = (Chorus*)calloc(1, sizeof(Chorus));
    if (!self) return NULL;

    self->sample_rate = rate;
    self->phase = 0.0f;

    self->buffer_size = (uint32_t)(BUFFER_SECONDS * rate);
    self->delay_buffer = (float*)calloc(self->buffer_size, sizeof(float));
    if (!self->delay_buffer) {
        free(self);
        return NULL;
    }

    self->buffer_pos = 0;

    return (LV2_Handle)self;
}

static void
connect_port(LV2_Handle instance,
             uint32_t port,
             void* data)
{
    Chorus* self = (Chorus*)instance;

    switch (port) {
        case PORT_RATE:
            self->rate = (const float*)data;
            break;
        case PORT_DEPTH:
            self->depth = (const float*)data;
            break;
        case PORT_MIX:
            self->mix = (const float*)data;
            break;
        case PORT_INPUT:
            self->input = (const float*)data;
            break;
        case PORT_OUTPUT_LEFT:
            self->output_left = (float*)data;
            break;
        case PORT_OUTPUT_RIGHT:
            self->output_right = (float*)data;
            break;
    }
}

static void
activate(LV2_Handle instance)
{
    Chorus* self = (Chorus*)instance;
    self->phase = 0.0f;
    self->buffer_pos = 0;
    memset(self->delay_buffer, 0, self->buffer_size * sizeof(float));
}

static void
run(LV2_Handle instance, uint32_t n_samples)
{
    Chorus* self = (Chorus*)instance;

    // Rate is in Hz; depth and mix arrive as percentages.
    const float lfo_freq  = *self->rate;
    const float depth_pct = *self->depth;
    const float mix_pct   = *self->mix;

    const float depth_value = depth_pct * 0.01f;
    const float mix_value   = mix_pct * 0.01f;

    const float phase_increment = lfo_freq * 2.0f * (float)M_PI / (float)self->sample_rate;

    const float base_delay_samples = BASE_DELAY_SECONDS * (float)self->sample_rate;
    const float delay_depth = depth_value * DEPTH_MAX_SECONDS * (float)self->sample_rate;

    for (uint32_t i = 0; i < n_samples; ++i) {
        const float input_sample = self->input[i];

        self->delay_buffer[self->buffer_pos] = input_sample;

        // Sine modulation, as the analogue circuits this is voiced after used.
        const float lfo_sine = sinf(self->phase);
        self->phase += phase_increment;
        if (self->phase >= 2.0f * (float)M_PI) {
            self->phase -= 2.0f * (float)M_PI;
        }

        // Counter-phase L/R sweep: when one side stretches the other shortens.
        float delayed_left  = read_delayed(self, base_delay_samples + lfo_sine * delay_depth);
        float delayed_right = read_delayed(self, base_delay_samples - lfo_sine * delay_depth);

        // Stand-in for the BBD's soft clipping. Normalised by the same factor
        // so unity input stays near unity out.
        delayed_left  = tanhf(delayed_left * 1.2f) / 1.2f;
        delayed_right = tanhf(delayed_right * 1.2f) / 1.2f;

        self->output_left[i]  = input_sample * (1.0f - mix_value) + delayed_left * mix_value;
        self->output_right[i] = input_sample * (1.0f - mix_value) + delayed_right * mix_value;

        self->buffer_pos = (self->buffer_pos + 1) % self->buffer_size;
    }
}

static void
deactivate(LV2_Handle instance)
{
    // State is reset in activate(), so there is nothing to tear down here.
    (void)instance;
}

static void
cleanup(LV2_Handle instance)
{
    Chorus* self = (Chorus*)instance;
    free(self->delay_buffer);
    free(self);
}

static const void*
extension_data(const char* uri)
{
    (void)uri;
    return NULL;
}

static const LV2_Descriptor descriptor = {
    PLUGIN_URI,
    instantiate,
    connect_port,
    activate,
    run,
    deactivate,
    cleanup,
    extension_data
};

LV2_SYMBOL_EXPORT
const LV2_Descriptor*
lv2_descriptor(uint32_t index)
{
    switch (index) {
        case 0:
            return &descriptor;
        default:
            return NULL;
    }
}
