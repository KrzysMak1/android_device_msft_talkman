#ifndef TALKMAN_WINDOWS_VIBRANCE_SCE40_H
#define TALKMAN_WINDOWS_VIBRANCE_SCE40_H

#include <math.h>
#include <stdint.h>

/* MSM8992 VFE44 SCE40 (Skin Color Enhancement, registers 0x694..0x718, 34 dwords,
 * enabled by VFE_MODULE_CFG 0x018 bit 20 = 0x00100000).
 *
 * Register layout verified identically in Windows qccamisp8992.sys:0x425e10
 * and Clark libmmcamera_isp_sce40.so:0x3548:
 *   words[ 0.. 4] (0x694..0x6a4): triangle 0..4 Cr vertices: (Cr0&ff) | ((Cr1&ff)<<8) | ((Cr2&ff)<<16)
 *   words[ 5.. 9] (0x6a8..0x6b8): triangle 0..4 Cb vertices: (Cb0&ff) | ((Cb1&ff)<<8) | ((Cb2&ff)<<16)
 *   words[10..15] (0x6bc..0x6d0): tri 0..4 + outside: (coeffA & 0xfff) | ((coeffB & 0xfff) << 16)
 *   words[16..21] (0x6d4..0x6e8): tri 0..4 + outside: (coeffD & 0xfff) | ((coeffE & 0xfff) << 16)
 *   words[22..27] (0x6ec..0x700): tri 0..4 + outside: (offsetC & 0x1ffff) | ((matrix_shift & 0xf) << 20)
 *   words[28..33] (0x704..0x718): tri 0..4 + outside: (offsetF & 0x1ffff) | ((offset_shift & 0xf) << 20)
 *
 * Hardware formula (signed s8 Cr = V - 128, Cb = U - 128):
 *   Cr_out = (((A * Cr + B * Cb) >> matrix_shift) + C) >> offset_shift
 *   Cb_out = (((D * Cr + E * Cb) >> matrix_shift) + F) >> offset_shift
 *
 * Skin hue mask from Icaros.dll:0x1013ba5c / 0x1013bd28 (Quadrant 2: Cb <= 0, Cr >= 0):
 *   cos(hue) = u / r = Cb / sqrt(Cb^2 + Cr^2):
 *   - 105..110 deg (cos in [-0.3420, -0.2588]): edge transition -> 0.8f
 *   - 110..145 deg (cos in [-0.8192, -0.3420]): core skin       -> skin_strength (DCC 0.15f, ctor 0.20f)
 *   - 145..150 deg (cos in [-0.8660, -0.8192]): edge transition -> 0.8f
 *   - outside 105..150 deg                    : full vibrance   -> 1.0f
 *
 * Radial curve from Icaros.dll:0x1013c0cc control points (8-bit radius r):
 *   (3,3), (8,16), (18,33), (24,40), (30,47), (44,56), (52,59), (63,66), (68,68).
 * Mean fractional radial boost (lut[r]-r)/r over natural mid-chroma r in [16..48] is ~0.42f.
 * Combined with YBoost high-ISO chroma desaturation (yboost_sat in [0.6875..1.0]):
 *   scale(zone) = yboost_sat * (1.0f + 0.42f * vib_strength * zone_weight).
 */

#define TALKMAN_VFE44_SCE40_OFFSET 0x694u
#define TALKMAN_VFE44_SCE40_WORDS  34u
#define TALKMAN_VFE44_SCE40_BYTES  (TALKMAN_VFE44_SCE40_WORDS * 4u)
#define TALKMAN_VFE44_MODCFG_SCE_BIT (1u << 20)

#define TALKMAN_VIBRANCE_RADIAL_GAIN 0.42f
#define TALKMAN_VIBRANCE_EDGE_WEIGHT 0.80f

struct talkman_sce40_tri {
    int8_t cr[3];
    int8_t cb[3];
};

/* Five CCW triangles in the signed (Cr, Cb) plane covering Q2 [105..150 deg]
 * out to radius R=127 (all cross products (cr1-cr0)*(cb2-cb0) - (cb1-cb0)*(cr2-cr0) > 0,
 * matching Qualcomm VFE44 SCE40 Chromatix winding at qccamrearsensor:0x502f8+0x6ab0). */
static const struct talkman_sce40_tri talkman_re16_skin_tris[5] = {
    /* T0: 105.00..110.00 deg (edge transition, 0.8x) */
    { .cr = { 0, 119, 123 }, .cb = { 0,  -43,  -33 } },
    /* T1: 110.00..121.67 deg (core skin, skin_strength) */
    { .cr = { 0, 108, 119 }, .cb = { 0,  -67,  -43 } },
    /* T2: 121.67..133.33 deg (core skin, skin_strength) */
    { .cr = { 0,  92, 108 }, .cb = { 0,  -87,  -67 } },
    /* T3: 133.33..145.00 deg (core skin, skin_strength) */
    { .cr = { 0,  73,  92 }, .cb = { 0, -104,  -87 } },
    /* T4: 145.00..150.00 deg (edge transition, 0.8x) */
    { .cr = { 0,  64,  73 }, .cb = { 0, -110, -104 } },
};

static inline float talkman_re16_clampf(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* Exact Icaros.dll:0x1013bd28 Q2 skin hue weight for signed (u=Cb, v=Cr). */
static inline float talkman_icaros_skin_hue_weight(float u, float v, float core_factor,
                                                   float edge_factor)
{
    if (u <= 0.0f && v >= 0.0f) {
        float r = sqrtf(u * u + v * v);
        if (r < 1.0f) r = 1.0f;
        float cos_u = u / r;
        if (cos_u >= -0.81915206f && cos_u <= -0.34202014f)
            return core_factor;
        if ((cos_u > -0.34202014f && cos_u <= -0.25881904f) ||
            (cos_u >= -0.86602540f && cos_u < -0.81915206f))
            return edge_factor;
    }
    return 1.0f;
}

static inline uint32_t talkman_sce40_pack_tri_axis(const int8_t v[3])
{
    return ((uint32_t)(uint8_t)v[0]) |
           ((uint32_t)(uint8_t)v[1] << 8) |
           ((uint32_t)(uint8_t)v[2] << 16);
}

static inline void talkman_sce40_pack_scale(float scale, uint32_t *ab_word,
                                            uint32_t *de_word, uint32_t *c_word,
                                            uint32_t *f_word)
{
    /* Pure isotropic chroma scaling around neutral (0,0):
     * A = E = round(scale * (1 << offset_shift)), B = D = C = F = 0, matrix_shift = 0.
     * Matches libmmcamera_isp_sce40.so:0x3638..0x36e0 (s12 range [-2046, 2046]). */
    float s = talkman_re16_clampf(scale, 0.25f, 1.99f);
    uint32_t offset_shift = 10u; /* Q10: 1.0 -> 1024, max 1.99 -> 2038 <= 2046 */
    float scaled = s * (float)(1u << offset_shift);
    int32_t q = (int32_t)(scaled >= 0.0f ? scaled + 0.5f : scaled - 0.5f);
    if (q < -2046) q = -2046;
    if (q > 2046)  q = 2046;
    uint32_t q12 = (uint32_t)q & 0xfffu;
    *ab_word = q12;                /* coeffA = q, coeffB = 0 */
    *de_word = q12 << 16;          /* coeffD = 0, coeffE = q */
    *c_word  = 0u;                 /* offsetC = 0, matrix_shift = 0 */
    *f_word  = offset_shift << 20; /* offsetF = 0, offset_shift = 10 */
}

struct talkman_re16_sce40_scales {
    float outside;
    float edge_skin;
    float core_skin;
};

static inline void talkman_re16_build_sce40(float vib_strength, float skin_strength,
                                            float yboost_sat,
                                            uint32_t out_words[TALKMAN_VFE44_SCE40_WORDS],
                                            struct talkman_re16_sce40_scales *out_scales)
{
    float vib  = talkman_re16_clampf(vib_strength, 0.0f, 1.0f);
    float skin = talkman_re16_clampf(skin_strength, 0.0f, 1.0f);
    float yb   = talkman_re16_clampf(yboost_sat, 0.25f, 1.0f);

    float s_out  = yb * (1.0f + TALKMAN_VIBRANCE_RADIAL_GAIN * vib);
    float s_edge = yb * (1.0f + TALKMAN_VIBRANCE_RADIAL_GAIN * vib * TALKMAN_VIBRANCE_EDGE_WEIGHT);
    float s_core = yb * (1.0f + TALKMAN_VIBRANCE_RADIAL_GAIN * vib * skin);

    if (out_scales) {
        out_scales->outside   = s_out;
        out_scales->edge_skin = s_edge;
        out_scales->core_skin = s_core;
    }

    for (unsigned i = 0; i < 5u; ++i) {
        out_words[i]      = talkman_sce40_pack_tri_axis(talkman_re16_skin_tris[i].cr);
        out_words[5u + i] = talkman_sce40_pack_tri_axis(talkman_re16_skin_tris[i].cb);
    }

    const float zone_scales[6] = {
        s_edge, /* T0: 105..110 deg */
        s_core, /* T1: 110..121.67 deg */
        s_core, /* T2: 121.67..133.33 deg */
        s_core, /* T3: 133.33..145 deg */
        s_edge, /* T4: 145..150 deg */
        s_out,  /* Outside: all non-skin hues */
    };
    for (unsigned i = 0; i < 6u; ++i) {
        talkman_sce40_pack_scale(zone_scales[i],
                                 &out_words[10u + i],
                                 &out_words[16u + i],
                                 &out_words[22u + i],
                                 &out_words[28u + i]);
    }
}

#endif
