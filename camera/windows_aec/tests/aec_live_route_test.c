/* End-to-end host test compiling the REAL production aec_live.c with stubs only
 * for Android platform calls (properties, logging, dlopen/sensor_open_lib,
 * talkman_aec_mode_v1). Drives talkman_windows_aec_stream_v1() and
 * talkman_windows_aec_native() on real ctx/out buffers across scripted sequences. */
#define _GNU_SOURCE
#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <dlfcn.h>

#include "hoststubs/sys/system_properties.h"
#include "hoststubs/android/log.h"
/* Minimal host-64 stub for the ARM32-only clark_sensor_abi.h (only fields read by sensor_limits()). */
#define DUCATI_CLARK_ABI_H
struct ducati_sensor_lib {
    struct { float min_gain, max_analog_gain, max_gain; uint32_t max_linecount; } aec;
    struct { uint32_t margin; } exposure_addresses;
};
#include "../physical_timing.h"

/* Controllable platform stubs. */
static struct {
    const char *windowsae;
    const char *flashnative;
    const char *rearflashwin;
} g_props = {"2", "1", "0"};

static int (*extra_property)(const char *, char *);
int __system_property_get(const char *name, char *value)
{
    const char *v = "";
    if (!strcmp(name, "persist.camera.talkman.windowsae")) v = g_props.windowsae;
    else if (!strcmp(name, "persist.camera.talkman.flashnative")) v = g_props.flashnative;
    else if (!strcmp(name, "persist.vendor.camera.talkman.re16.rearflashwin")) v = g_props.rearflashwin;
    else if (extra_property) return extra_property(name, value);
    size_t n = strlen(v);
    if (n >= PROP_VALUE_MAX) n = PROP_VALUE_MAX - 1;
    memcpy(value, v, n);
    value[n] = '\0';
    return (int)n;
}

int __android_log_print(int prio, const char *tag, const char *fmt, ...)
{
    (void)prio;
    (void)tag;
    (void)fmt;
    return 0;
}

static struct ducati_sensor_lib g_rear_sensor = {
    .aec = {.min_gain = 1.f, .max_analog_gain = 8.f, .max_gain = 126.78125f, .max_linecount = 398407u},
    .exposure_addresses = {.margin = 20u},
};
static struct ducati_sensor_lib *stub_sensor_open_lib(void) { return &g_rear_sensor; }
static struct ducati_sensor_lib g_front_sensor = {
    .aec = {.min_gain = 1.f, .max_analog_gain = 16.f, .max_gain = 16.f, .max_linecount = 65526u},
    .exposure_addresses = {.margin = 9u},
};
static struct ducati_sensor_lib *stub_front_open(void) { return &g_front_sensor; }

static void *stub_dlopen(const char *path, int flags)
{
    (void)flags;
    if (path && strstr(path, "libmmcamera_mot_imx230_longexp.so"))
        return &g_rear_sensor;
    if (path && strstr(path, "libmmcamera_ducati.so"))
        return &g_front_sensor;
    return NULL;
}
static void *stub_dlsym(void *h, const char *sym)
{
    if (h == &g_rear_sensor && sym && !strcmp(sym, "sensor_open_lib"))
        return (void *)(uintptr_t)stub_sensor_open_lib;
    if (h == &g_front_sensor && sym && !strcmp(sym, "sensor_open_lib"))
        return (void *)(uintptr_t)stub_front_open;
    return NULL;
}
static int stub_dlclose(void *h) { (void)h; return 0; }

static struct talkman_aec_timing test_clock;
int talkman_aec_mode_v1(unsigned profile, uint64_t start, uint64_t now, struct talkman_aec_timing *out)
{
    if (test_clock.version) { *out = test_clock; return 0; }
    (void)profile; (void)start; (void)now; (void)out;
    return 1;
}

/* Redirect only dynamic loader platform calls when compiling real aec_live.c. */
#define dlopen  stub_dlopen
#define dlsym   stub_dlsym
#define dlclose stub_dlclose
#include "../aec_live.c"
#undef dlopen
#undef dlsym
#undef dlclose

static void put32(void *p, unsigned o, uint32_t v) { memcpy((uint8_t *)p + o, &v, 4); }
static void put_float(void *p, unsigned o, float v) { memcpy((uint8_t *)p + o, &v, 4); }

static uint32_t lines_of(uint32_t us, uint32_t ll, uint32_t vt)
{
    return (uint32_t)(((uint64_t)us * vt + (uint64_t)ll * 500000u) / ((uint64_t)ll * 1000000u));
}

static void seed_windows_reply(struct ae_state *s, uint32_t frame, uint32_t us,
                               uint16_t ag_q8, uint32_t dg_q8, uint32_t factory_iso,
                               uint8_t converged, uint64_t received_us)
{
    memset(&s->result, 0, sizeof(s->result));
    s->result.magic = TALKMAN_AEC_MAGIC;
    s->result.sequence = frame;
    s->result.frame = frame;
    s->result.profile = 0u;
    s->result.epoch = s->epoch;
    s->result.generation = s->generation;
    s->result.factory_base_iso = 80u;
    put32(s->result.original_AE, 0x00, us);
    s->result.original_AE[0x10] = 1u;
    memcpy(s->result.original_AE + 0x12, &ag_q8, 2);
    put32(s->result.original_AE, 0x1c, dg_q8);
    s->result.original_AE[0x3a] = converged;
    put32(s->result.original_AE, 0x44, factory_iso);
    s->received = received_us;
    s->have = 1;
}

static void setup_ctx(uint8_t *ctx, uint32_t ll, uint32_t vt, uint32_t fl, uint32_t led_mode)
{
    memset(ctx, 0, 0x9854);
    put32(ctx, 0x43b0, ll);
    put32(ctx, 0x43ac, vt);
    put32(ctx, 0x4398, fl);
    put32(ctx, 0x1254, led_mode);
}

static void setup_out(uint8_t *out, uint32_t frame, uint32_t lines, float gain,
                      uint32_t iso, uint32_t ll, uint32_t vt,
                      uint32_t out60, uint32_t out68, uint32_t out90)
{
    memset(out, 0, 0xd00);
    put32(out, 0xca0, 1u);
    put32(out, 0x8c, frame);
    put32(out, 0x00, 1u); /* settled */
    put_float(out, 0x04, gain);
    put32(out, 0x08, lines);
    put32(out, 0x30, iso);
    put_float(out, 0x7c, (float)((double)lines * ll / vt));
    put32(out, 0x60, out60);
    put32(out, 0x68, out68);
    put32(out, 0x90, out90);
}

int main(void)
{
    /* IMX230 real rear 30 fps mode tuple from physical_timing.h. */
    const uint32_t ll = 6024u, vt = 600000000u, fl = 3320u;
    static uint8_t ctx[0x9854];
    static uint8_t out[0xd00];

    /* 1. Switch OFF (default): rear AUTO light preview routes to native (fallback=6). */
    g_props.rearflashwin = "0";
    g_props.flashnative = "1";
    g_props.windowsae = "2";
    uint64_t t0 = now_us();
    talkman_windows_aec_stream_v1(0u, t0, 0x10000u, 0u);
    talkman_windows_aec_stream_v1(0u, t0, 0x10000u, 1u);
    setup_ctx(ctx, ll, vt, fl, 1u); /* AUTO */
    /* First SOF registers owner/limits. */
    setup_out(out, 10u, lines_of(12000u, ll, vt), 1.5f, 75u, ll, vt, 0u, 0u, 0u);
    talkman_windows_aec_native(ctx, 57u, NULL, out, 1);
    seed_windows_reply(&state[0], 11u, 10000u, 256u, 256u, 80u, 1u, now_us());
    setup_out(out, 11u, lines_of(12000u, ll, vt), 1.5f, 75u, ll, vt, 0u, 0u, 0u);
    talkman_windows_aec_native(ctx, 57u, NULL, out, 1);
    assert(state[0].fallback == 6u);
    assert(get32(out, 8) == lines_of(12000u, ll, vt)); /* native stayed untouched */

    /* Property flipped mid-stream must NOT take effect until stream restart (latched!). */
    g_props.rearflashwin = "1";
    setup_out(out, 12u, lines_of(12000u, ll, vt), 1.5f, 75u, ll, vt, 0u, 0u, 0u);
    talkman_windows_aec_native(ctx, 57u, NULL, out, 1);
    assert(state[0].fallback == 6u);

    /* 2. Stream restart with rearflashwin=1 latched: AUTO light preview uses Windows AE (route=0)! */
    talkman_windows_aec_stream_v1(0u, t0, 0x10000u, 2u);
    uint64_t t1 = now_us() + 1000u;
    talkman_windows_aec_stream_v1(0u, t1, 0x20000u, 0u);
    talkman_windows_aec_stream_v1(0u, t1, 0x20000u, 1u);
    assert(state[0].rear_flash.enabled == 1u);

    /* Establish owner/limits and seed a 10ms @ 1.0x anti-banded Windows reply. */
    setup_out(out, 20u, lines_of(10000u, ll, vt), 1.0f, 50u, ll, vt, 0u, 0u, 0u);
    talkman_windows_aec_native(ctx, 57u, NULL, out, 1);
    assert(state[0].fallback == 5u); /* waiting for first reply */

    seed_windows_reply(&state[0], 21u, 10000u, 256u, 256u, 80u, 1u, now_us());
    setup_out(out, 21u, lines_of(14000u, ll, vt), 1.5f, 75u, ll, vt, 0u, 0u, 0u);
    talkman_windows_aec_native(ctx, 57u, NULL, out, 1);
    assert(state[0].fallback == 0u); /* Windows drives preview! */
    assert(get32(out, 8) == lines_of(10000u, ll, vt));
    assert(get32(ctx, 0x12e4) == lines_of(10000u, ll, vt)); /* native ctx seeded! */

    /* 3. Precapture / pre-flash starts -> immediate hand-over to native (route=4), out untouched! */
    put32(ctx, 0x8d2c, 1u); /* preflash active */
    setup_out(out, 22u, lines_of(8000u, ll, vt), 2.5f, 125u, ll, vt, 1u, 1u, 1u);
    talkman_windows_aec_native(ctx, 57u, NULL, out, 1);
    assert(state[0].fallback == 4u);
    assert(get32(out, 8) == lines_of(8000u, ll, vt));
    assert(fabsf(get_float(out, 4) - 2.5f) < 1e-5f);

    /* 4. Flash ends; during dark settle stays native (4); after settle returns smoothly to Windows! */
    put32(ctx, 0x8d2c, 0u);
    setup_out(out, 23u, lines_of(20000u, ll, vt), 2.0f, 100u, ll, vt, 0u, 0u, 0u);
    talkman_windows_aec_native(ctx, 57u, NULL, out, 1);
    assert(state[0].fallback == 4u); /* within 400ms settle */

    /* Advance led_active_us backward by 500ms to simulate elapsed dark settle cleanly,
     * seed fresh post-LED Windows reply (10ms @ 1.0x = 10k vs native 40k -> 4x gap). */
    state[0].rear_flash.led_active_us -= 500000u;
    seed_windows_reply(&state[0], 30u, 10000u, 256u, 256u, 80u, 1u, now_us());
    double prev_prod = 40000.0;
    unsigned returned = 0u;
    for (uint32_t f = 24u; f < 45u; ++f) {
        setup_out(out, f, lines_of(20000u, ll, vt), 2.0f, 100u, ll, vt, 0u, 0u, 0u);
        talkman_windows_aec_native(ctx, 57u, NULL, out, 1);
        double cur_prod = talkman_front_start_product(get32(out, 8), ll, vt, get_float(out, 4));
        if (state[0].fallback == 0u) {
            if (!returned) returned = f;
            double ratio = cur_prod / prev_prod;
            assert(ratio >= 1.0 / 1.125 && ratio <= 1.125); /* NO exposure jump! */
        }
        prev_prod = cur_prod;
    }
    assert(returned > 0u);

    /* 5. Clean teardown. */
    talkman_windows_aec_close(ctx);
    assert(state[0].rear_flash.enabled == 0u);

    puts("PASS aec_live_route_test (real aec_live.c)");
    return 0;
}
