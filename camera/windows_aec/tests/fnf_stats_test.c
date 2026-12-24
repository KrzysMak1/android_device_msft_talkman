/* Host test of fnf_stats.h and talkman_arc_fnf_input.inc (run.sh). */
#define _GNU_SOURCE
#include <assert.h>
#include <stdlib.h>
#include "../fnf_stats.h"

static const char *set_keys[8];
static int32_t set_values[8];
static unsigned set_count, fail_at = 99;
static int set_i32(uintptr_t image, uintptr_t key, uintptr_t value)
{
    assert(image == 42 && set_count < 8);
    if (set_count == fail_at)
        return 1;
    set_keys[set_count] = (const char *)key;
    set_values[set_count++] = (int32_t)value;
    return 0;
}
#define FN(type, address) ((void)sizeof(char[(address) == 0x100bfe0c ? 1 : -1]), set_i32)
#define __android_log_print(...) ((void)0)
static int harness(void)
{
    uintptr_t image = 42;
#include "../../windows_arc/talkman_arc_fnf_input.inc"
    return 0;
}

static void collect(void)
{
    uint8_t aec[0x400] = {0}, alg[0x40] = {0};
    const int32_t in[4] = {200, 180, 60, 321};
    static const unsigned at[4] = {0x2ec, 0x2f0, 0x2fc, 0x310};
    int32_t v[4];
    for (unsigned i = 0; i < 4; ++i)
        memcpy(aec + at[i], &in[i], 4);
    assert(talkman_fnf_collect(aec, alg, 321, v) && !memcmp(v, in, sizeof(v)));
    assert(!talkman_fnf_collect(aec, alg, 320, v)); /* lux of another frame */
    assert(!talkman_fnf_collect(aec, NULL, 321, v));
    const unsigned flags[3] = {0x19, 0x23, 0x2f};
    for (unsigned i = 0; i < 3; ++i) {
        alg[flags[i]] = 1;
        assert(!talkman_fnf_collect(aec, alg, 321, v));
        alg[flags[i]] = 0;
    }
    memset(aec + 0x2fc, 0xff, 4); /* stats init value -1 */
    assert(!talkman_fnf_collect(aec, alg, 321, v));
}

static struct talkman_fnf_tracker tracked(void)
{
    struct talkman_fnf_tracker t = {0};
    struct talkman_fnf_led led = {0};
    const int32_t dark[4] = {50, 20, 8, 500}, lit[4] = {220, 190, 70, 480};
    const uint64_t s = 1000000;
    assert(!talkman_fnf_track(&t, 1, &led, 1, s, dark)); /* LED state never observed */
    talkman_fnf_led_update(&led, 0, s, 10);
    assert(!talkman_fnf_track(&t, 1, &led, 11, s + 100000, dark) && !t.nf_us); /* settling */
    assert(!talkman_fnf_track(&t, 1, &led, 30, s + 700000, dark) && t.nf_us == s + 700000);
    talkman_fnf_led_update(&led, TALKMAN_FNF_LED_PREFLASH, s + 800000, 33);
    talkman_fnf_led_update(&led, TALKMAN_FNF_LED_PREFLASH, s + 900000, 36); /* keeps the onset */
    assert(led.since_us == s + 800000 && led.since_frame == 33);
    assert(!talkman_fnf_track(&t, 1, &led, 40, s + 900000, lit));  /* too soon in time */
    assert(!talkman_fnf_track(&t, 1, &led, 35, s + 1000000, lit)); /* too soon in frames */
    assert(!talkman_fnf_track(&t, 1, &led, 40, s + 700000, lit));  /* submitted before the onset */
    assert(talkman_fnf_track(&t, 1, &led, 40, s + 1000000, lit) && t.f_us == s + 1000000);
    return t;
}

static void tracker(void)
{
    struct talkman_fnf_tracker t = tracked();
    struct talkman_fnf_led led = {0};
    const int32_t v[4] = {1, 2, 3, 4};
    /* A new epoch drops the old no-flash sample: pre-flash alone never publishes. */
    talkman_fnf_led_update(&led, TALKMAN_FNF_LED_PREFLASH, 3000000, 90);
    assert(!talkman_fnf_track(&t, 2, &led, 100, 3400000, v) && !t.nf_us && !t.f_us);
    /* Strobe and focus assist are neither sample. */
    const uint32_t other[2] = {TALKMAN_FNF_LED_STROBE,
                               TALKMAN_FNF_LED_FOCUS | TALKMAN_FNF_LED_PREFLASH};
    for (unsigned i = 0; i < 2; ++i) {
        t = tracked();
        talkman_fnf_led_update(&led, other[i], 2500000, 80);
        assert(!talkman_fnf_track(&t, 1, &led, 90, 3000000, v) && t.f_us == 2000000 && t.nf[0] == 50);
    }
    /* Stale no-flash sample. */
    t = tracked();
    talkman_fnf_led_update(&led, TALKMAN_FNF_LED_PREFLASH, 9000000, 300);
    assert(!talkman_fnf_track(&t, 1, &led, 310, 9500000, v));
}

static void record(const char *path)
{
    struct talkman_fnf_tracker t = tracked();
    struct talkman_fnf_file f, g;
    uint32_t seq = 0;
    unlink(path);
    assert(!talkman_fnf_read(path, 0, &g)); /* missing */
    assert(!talkman_fnf_publish(path, 0, &seq, &t) && talkman_fnf_read(path, 0, &f));
    assert(f.seq_head == 1 && f.v[0] == 50 && f.v[3] == 500 && f.v[4] == 220 && f.v[7] == 480);
    assert(!talkman_fnf_read(path, 1, &g)); /* other camera */
    assert(!talkman_fnf_parse(&f, sizeof(f) - 1, 0, &g));
    /* Torn write: every single-byte change of the covered record is rejected. */
    for (size_t i = 0; i < offsetof(struct talkman_fnf_file, reserved); ++i) {
        uint8_t b[sizeof(f)];
        memcpy(b, &f, sizeof(f));
        b[i] ^= 1;
        assert(!talkman_fnf_parse(b, sizeof(b), 0, &g));
    }
    /* New head with the old body and tail. */
    g = f;
    g.seq_head++;
    g.fnv = talkman_fnf_hash(&g);
    assert(!talkman_fnf_parse(&g, sizeof(g), 0, &f));
    /* Incomplete set. */
    assert(talkman_fnf_read(path, 0, &f));
    g = f;
    g.mask = 0x7f;
    g.fnv = talkman_fnf_hash(&g);
    assert(!talkman_fnf_parse(&g, sizeof(g), 0, &f));
    assert(!truncate(path, 40) && !talkman_fnf_read(path, 0, &f));
    unlink(path);
}

static void freshness(void)
{
    struct talkman_fnf_file f = {.nf_us = 10000000, .f_us = 11000000};
    const uint64_t now = 13000000, ref = 9800000, flash = 11600000;
    assert(talkman_fnf_matches(&f, now, ref, flash));
    assert(!talkman_fnf_matches(&f, now, 0, flash));
    assert(!talkman_fnf_matches(&f, now, ref, 0));
    assert(!talkman_fnf_matches(&f, now, ref + 4000000, flash)); /* NF far from the reference */
    assert(!talkman_fnf_matches(&f, now, ref, flash + 3000000));  /* F far from the flash frame */
    assert(!talkman_fnf_matches(&f, now, ref, f.f_us - 200000));  /* F sampled after the flash frame */
    assert(!talkman_fnf_matches(&f, f.f_us + TALKMAN_FNF_AGE_US + 1, ref, flash));
    assert(!talkman_fnf_matches(&f, f.f_us - 1, ref, flash)); /* other clock */
    f.nf_us = f.f_us;
    assert(!talkman_fnf_matches(&f, now, ref, flash));
    f.nf_us = f.f_us - TALKMAN_FNF_PAIR_US - 1;
    assert(!talkman_fnf_matches(&f, now, f.nf_us, flash));
}

static void environment(void)
{
    const int32_t v[8] = {50, 20, 8, 500, 220, 190, 70, 480};
    int32_t out[8];
    char s[96];
    assert(talkman_fnf_format(v, s, sizeof(s)) && talkman_fnf_env_parse(s, out) && !memcmp(v, out, sizeof(v)));
    const char *bad[] = {NULL, "", "1,2,3,4,5,6,7", "1,2,3,4,5,6,7,8,9", "1,2,3,4,5,6,7,8x",
                         "1,2,3,4,5,6,7,-1", "1,,3,4,5,6,7,8", " 1,2,3,4,5,6,7,8",
                         "1,2,3,4,5,6,7,999999999", "70000,2,3,4,5,6,7,8"};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); ++i)
        assert(!talkman_fnf_env_parse(bad[i], out));

    unsetenv("TALKMAN_ARC_FNF_STATS");
    assert(!harness() && !set_count);
    setenv("TALKMAN_ARC_FNF_STATS", "1,2,3,4,5,6,7", 1);
    assert(!harness() && !set_count);
    setenv("TALKMAN_ARC_FNF_STATS", s, 1);
    assert(!harness() && set_count == 8 && !memcmp(set_values, v, sizeof(v)));
    assert(!strcmp(set_keys[0], "OPS.AEC.NF.P97Index") && !strcmp(set_keys[3], "OPS.AEC.NF.LuxLevel"));
    assert(!strcmp(set_keys[6], "OPS.AEC.F.Average") && !strcmp(set_keys[7], "OPS.AEC.F.LuxLevel"));
    set_count = 0;
    fail_at = 5;
    assert(harness() == 141);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    collect();
    tracker();
    record(argv[1]);
    freshness();
    environment();
    puts("PASS fnf_stats");
    return 0;
}
