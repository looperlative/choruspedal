// Copyright (C) 2026 Robert Amstadt
// SPDX-License-Identifier: GPL-3.0-only

/* Offline smoke test for the Looperlative Chorus DSP.
 *
 *     make test
 *
 * dlopens the NATIVE build of the plugin and drives it through the real LV2
 * entry points - lv2_descriptor, instantiate, connect_port, activate, run,
 * cleanup - so it exercises the same code path a host does, not a copy of the
 * maths. Runs on the host only; nothing here ships in the bundle.
 *
 * What it is actually guarding:
 *
 *   1. The delay line reads back with the right interpolation weight. The
 *      original code took the fractional part of the DELAY, but the read
 *      position is (write head - delay), so the two run in opposite directions
 *      and the interpolation was inverted. That is inaudible as a click and
 *      shows up only as extra noise on the modulated signal, which is exactly
 *      the kind of bug that survives a listening test - hence the impulse
 *      placement check below, which pins the weight numerically.
 *
 *   2. Left and right are genuinely different signals. The counter-phase sweep
 *      is the whole point of the stereo output; if the two delay reads ever
 *      collapse to the same value the pedal still "works" and just quietly
 *      stops being a stereo chorus.
 *
 *   3. Nothing produces NaN/Inf and nothing runs off the end of the buffer,
 *      including at the extremes of every control.
 */

#include <dlfcn.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <lv2/core/lv2.h>

#define EXPECTED_URI "http://looperlative.com/plugins/chorus"

#define SR 48000.0
#define BLOCK 256

enum { P_RATE, P_DEPTH, P_MIX, P_IN, P_OUT_L, P_OUT_R };

static int failures = 0;

static void
check(int ok, const char* label)
{
    printf("  %s  %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) failures++;
}

static void
checkf(int ok, const char* label, const char* fmt, double a, double b)
{
    if (ok) {
        printf("  PASS  %s\n", label);
    } else {
        printf("  FAIL  %s  <- ", label);
        printf(fmt, a, b);
        printf("\n");
        failures++;
    }
}

/* One instance, wired up and activated. */
typedef struct {
    const LV2_Descriptor* desc;
    LV2_Handle handle;
    float rate, depth, mix;
    float in[BLOCK], out_l[BLOCK], out_r[BLOCK];
} Rig;

static void
rig_init(Rig* r, const LV2_Descriptor* desc, float rate, float depth, float mix)
{
    memset(r, 0, sizeof(*r));
    r->desc = desc;
    r->rate = rate; r->depth = depth; r->mix = mix;

    r->handle = desc->instantiate(desc, SR, "./", NULL);
    if (!r->handle) { fprintf(stderr, "instantiate failed\n"); exit(1); }

    desc->connect_port(r->handle, P_RATE,  &r->rate);
    desc->connect_port(r->handle, P_DEPTH, &r->depth);
    desc->connect_port(r->handle, P_MIX,   &r->mix);
    desc->connect_port(r->handle, P_IN,    r->in);
    desc->connect_port(r->handle, P_OUT_L, r->out_l);
    desc->connect_port(r->handle, P_OUT_R, r->out_r);

    if (desc->activate) desc->activate(r->handle);
}

static void
rig_free(Rig* r)
{
    if (r->desc->deactivate) r->desc->deactivate(r->handle);
    r->desc->cleanup(r->handle);
}

/* --- 1. impulse lands at the base delay, fully wet ------------------------
 * Rate 0 freezes the LFO at phase 0, where sin() is 0, so both sides read
 * exactly the base delay of 4.5 ms = 216 samples at 48 kHz. That is an integer
 * number of samples, so a unit impulse must come back out as a single sample at
 * 216 with nothing either side - which is only true if the interpolation weight
 * is on the correct sample. With the weight inverted the energy lands on 215
 * instead, or smears across both.
 */
static void
test_impulse_position(const LV2_Descriptor* desc)
{
    Rig r;
    rig_init(&r, desc, 0.0f, 0.0f, 100.0f);   /* wet only, no modulation */

    memset(r.in, 0, sizeof(r.in));
    r.in[0] = 1.0f;
    desc->run(r.handle, BLOCK);       /* impulse goes in at t=0 */

    memset(r.in, 0, sizeof(r.in));
    desc->run(r.handle, BLOCK);       /* silence; the echo appears in here */

    /* 216 samples after t=0, i.e. sample 216 of the FIRST block.
     *
     * Round, do not truncate: 0.0045 * 48000 is 215.99999... in binary floating
     * point, so a cast to int gives 215 and the test would fail against a
     * perfectly correct plugin. The plugin itself computes this in float, where
     * the same product rounds to exactly 216.0. */
    const int expect = (int)lround(0.0045 * SR);

    /* Find the largest output sample across both blocks' worth of history by
     * re-running: simpler to just look in block one, where it falls. */
    rig_free(&r);

    rig_init(&r, desc, 0.0f, 0.0f, 100.0f);
    memset(r.in, 0, sizeof(r.in));
    r.in[0] = 1.0f;
    desc->run(r.handle, BLOCK);

    int peak = 0;
    for (int i = 1; i < BLOCK; ++i) {
        if (fabsf(r.out_l[i]) > fabsf(r.out_l[peak])) peak = i;
    }

    checkf(peak == expect, "impulse returns at the 4.5 ms base delay",
           "peak at %.0f, expected %.0f", (double)peak, (double)expect);

    /* The neighbours must be silent: all the energy on one sample means the
     * interpolator put the full weight on the right side. */
    float neighbour = fmaxf(fabsf(r.out_l[peak - 1]), fabsf(r.out_l[peak + 1]));
    checkf(neighbour < 1e-4f * fabsf(r.out_l[peak]),
           "interpolation puts the energy on one sample, not smeared",
           "peak %.4f, largest neighbour %.4f", (double)r.out_l[peak], (double)neighbour);

    rig_free(&r);
}

/* --- 2. the two outputs are actually different --------------------------- */
static void
test_stereo_difference(const LV2_Descriptor* desc)
{
    Rig r;
    rig_init(&r, desc, 2.0f, 100.0f, 100.0f);

    double diff = 0.0;
    double phase = 0.0;
    for (int b = 0; b < 40; ++b) {
        for (int i = 0; i < BLOCK; ++i) {
            r.in[i] = (float)sin(phase);
            phase += 2.0 * M_PI * 440.0 / SR;
        }
        desc->run(r.handle, BLOCK);
        for (int i = 0; i < BLOCK; ++i) {
            diff += fabs((double)r.out_l[i] - (double)r.out_r[i]);
        }
    }
    diff /= (40.0 * BLOCK);

    checkf(diff > 0.01, "left and right differ (counter-phase sweep is live)",
           "mean |L-R| = %.6f, wanted > %.2f", diff, 0.01);

    rig_free(&r);
}

/* --- 3. dry at mix 0 ----------------------------------------------------- */
static void
test_dry_passthrough(const LV2_Descriptor* desc)
{
    Rig r;
    rig_init(&r, desc, 1.0f, 70.0f, 0.0f);

    double phase = 0.0, err = 0.0;
    for (int i = 0; i < BLOCK; ++i) {
        r.in[i] = (float)sin(phase);
        phase += 2.0 * M_PI * 440.0 / SR;
    }
    desc->run(r.handle, BLOCK);
    for (int i = 0; i < BLOCK; ++i) {
        err += fabs((double)r.out_l[i] - (double)r.in[i]);
        err += fabs((double)r.out_r[i] - (double)r.in[i]);
    }

    checkf(err < 1e-4, "mix 0 passes the dry signal through untouched",
           "total error %.8f over %.0f samples", err, (double)(2 * BLOCK));

    rig_free(&r);
}

/* --- 4. every control extreme stays finite ------------------------------- */
static void
test_extremes(const LV2_Descriptor* desc)
{
    const float rates[]  = { 0.1f, 1.0f, 9.0f };
    const float depths[] = { 0.0f, 50.0f, 100.0f };
    const float mixes[]  = { 0.0f, 50.0f, 100.0f };

    int bad = 0;
    for (unsigned a = 0; a < 3; ++a)
    for (unsigned b = 0; b < 3; ++b)
    for (unsigned c = 0; c < 3; ++c) {
        Rig r;
        rig_init(&r, desc, rates[a], depths[b], mixes[c]);

        double phase = 0.0;
        for (int blk = 0; blk < 20; ++blk) {
            for (int i = 0; i < BLOCK; ++i) {
                r.in[i] = (float)sin(phase);
                phase += 2.0 * M_PI * 220.0 / SR;
            }
            desc->run(r.handle, BLOCK);
            for (int i = 0; i < BLOCK; ++i) {
                if (!isfinite(r.out_l[i]) || !isfinite(r.out_r[i]) ||
                    fabsf(r.out_l[i]) > 4.0f || fabsf(r.out_r[i]) > 4.0f) {
                    bad++;
                }
            }
        }
        rig_free(&r);
    }

    checkf(bad == 0, "all 27 control combinations stay finite and bounded",
           "%.0f bad samples (limit %.0f)", (double)bad, 0.0);
}

/* --- 5. a zero-length run() is a no-op ----------------------------------
 * Hosts do call run(0). A loop that assumes n_samples > 0, or an index that
 * advances anyway, corrupts the delay line for every later block.
 */
static void
test_zero_block(const LV2_Descriptor* desc)
{
    Rig r;
    rig_init(&r, desc, 1.0f, 70.0f, 50.0f);
    r.out_l[0] = 12345.0f;
    r.out_r[0] = 12345.0f;
    desc->run(r.handle, 0);
    check(r.out_l[0] == 12345.0f && r.out_r[0] == 12345.0f,
          "run(0) writes nothing");
    rig_free(&r);
}

int
main(int argc, char** argv)
{
    const char* path = (argc > 1) ? argv[1] : "./lv2chorus.so";

    void* lib = dlopen(path, RTLD_NOW);
    if (!lib) { fprintf(stderr, "dlopen %s: %s\n", path, dlerror()); return 1; }

    LV2_Descriptor_Function df =
        (LV2_Descriptor_Function)dlsym(lib, "lv2_descriptor");
    if (!df) { fprintf(stderr, "no lv2_descriptor in %s\n", path); return 1; }

    const LV2_Descriptor* desc = df(0);
    if (!desc) { fprintf(stderr, "lv2_descriptor(0) returned NULL\n"); return 1; }

    printf("Testing %s (%s):\n", path, desc->URI);
    check(strcmp(desc->URI, EXPECTED_URI) == 0, "descriptor URI matches the TTL");
    check(df(1) == NULL, "lv2_descriptor(1) returns NULL");

    test_impulse_position(desc);
    test_dry_passthrough(desc);
    test_stereo_difference(desc);
    test_extremes(desc);
    test_zero_block(desc);

    printf("\n");
    if (failures) {
        printf("%d check(s) FAILED\n", failures);
        return 1;
    }
    printf("all checks passed\n");
    dlclose(lib);
    return 0;
}
