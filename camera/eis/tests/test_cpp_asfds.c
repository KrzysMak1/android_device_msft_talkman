/* Host test of the re16.asfds decision. All filters here are synthetic. */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define TALKMAN_ASF_DS_DATA 1
static const int16_t talkman_asf_ds_filter[15] = {-1, -2, -3, -4, -5, -6, -7, -8, -9, -10, -11, -12, -13, -14, 632};
static const int16_t talkman_asf_tuned_filters[2][15] = {
    {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 1424},
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 836},
};
#include "../talkman_cpp_asfds.h"

static uint8_t hw[0x3200], frame[0x1000], before[sizeof(frame)];
static const size_t sizes[] = {0x1088, 0x108c, 0x10c0, 0x10c4, 0x317c, 0x3180};

static void setup(float vfe, float cpp, const int16_t *taps)
{
    memset(hw, 0, sizeof(hw));
    memset(frame, 0x5a, sizeof(frame));
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        const uint32_t v = 1920;
        memcpy(hw + sizes[i], &v, sizeof(v));
    }
    memcpy(hw + 0x31f0, &vfe, sizeof(vfe));
    memcpy(hw + 0x31f4, &cpp, sizeof(cpp));
    memcpy(hw + 0x41c, taps, 30);
    memcpy(frame + 0x480, taps, 30);
    memcpy(before, frame, sizeof(frame));
}

static enum tkd_asfds_result run(void)
{
    float ratio;
    return tkd_asfds_apply(hw, frame, &ratio);
}

static void unchanged(enum tkd_asfds_result expected)
{
    assert(run() == expected);
    assert(!memcmp(frame, before, sizeof(frame)));
}

int main(void)
{
    for (unsigned i = 0; i < 2; i++) {
        setup(1.25f, 0.4f, talkman_asf_tuned_filters[i]);
        assert(run() == TKD_ASFDS_APPLIED);
        assert(!memcmp(frame + 0x480, talkman_asf_ds_filter, 30));
        /* Only the 30 bytes of the filter change. */
        assert(!memcmp(frame, before, 0x480));
        assert(!memcmp(frame + 0x49e, before + 0x49e, sizeof(frame) - 0x49e));
    }
    setup(1.0f, 0.7001f, talkman_asf_tuned_filters[0]);
    unchanged(TKD_ASFDS_NOT_SCALED);
    setup(1.4f, 1.0f, talkman_asf_tuned_filters[0]);
    unchanged(TKD_ASFDS_NOT_SCALED);
    setup(1.0f, 0.6999f, talkman_asf_tuned_filters[0]);
    assert(run() == TKD_ASFDS_APPLIED);

    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        setup(1.0f, 0.5f, talkman_asf_tuned_filters[0]);
        memset(hw + sizes[i], 0, 4);
        unchanged(TKD_ASFDS_SCALE_UNKNOWN);
    }
    const float bad[] = {0.f, -1.f, 64.f, __builtin_nanf(""), __builtin_inff()};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        setup(bad[i], 0.5f, talkman_asf_tuned_filters[0]);
        unchanged(TKD_ASFDS_SCALE_UNKNOWN);
        setup(0.5f, bad[i], talkman_asf_tuned_filters[0]);
        unchanged(TKD_ASFDS_SCALE_UNKNOWN);
    }
    int16_t other[15];
    for (size_t i = 0; i < 15; i++) {
        memcpy(other, talkman_asf_tuned_filters[0], sizeof(other));
        other[i]++;
        setup(1.0f, 0.5f, other);
        unchanged(TKD_ASFDS_OTHER_FILTER);
    }
    /* A frame copy that is not the stored filter means the layout is not the expected one. */
    setup(1.0f, 0.5f, talkman_asf_tuned_filters[0]);
    hw[0x41c] ^= 1;
    unchanged(TKD_ASFDS_OTHER_FILTER);
    puts("PASS test_cpp_asfds");
    return 0;
}
