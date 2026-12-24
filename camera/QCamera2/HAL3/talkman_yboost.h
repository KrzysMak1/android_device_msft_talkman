#ifndef TALKMAN_YBOOST_H
#define TALKMAN_YBOOST_H
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include "talkman_blockread.h"
#include "../../windows_color/windows_saturation.h"

#define TALKMAN_YBOOST_PROP "persist.vendor.camera.talkman.re16.yboost"

// One cache per output stream. NV12 pairs are indexed in Cb,Cr byte order.
class TalkmanYBoost {
    struct Pair { uint8_t u, v; };
    union { Pair table[65536]; uint16_t table16[65536]; };
    unsigned lastStrength = 0, lastSkin = 0;
    float lastSat = 0;

    static Pair map(int u, int v, float strength, float skin, float sat) {
        // Icaros 0x1013c0cc -> 0x101a4628 at depth 8. Identity from 68 on.
        /* static const uint8_t curve[68]: read out of your own Windows Icaros.dll by
         * extract/wingen.py; not stored in the repository, see docs/EXTRACT.md. */
#include "talkman_yboost_curve.h"
        // 0x1013bd28 uses the rounded radius for both hue and projection.
        const int r = int(std::sqrt(float(u*u + v*v)) + 0.5f);
        if (r > 0 && unsigned(r) < sizeof(curve) && curve[r] != r) {
            const float x = float(u)/r, y = float(v)/r;
            float delta = (curve[r]-r)*strength;
            if (u <= 0 && v >= 0) {
                if (x >= -0.8192f && x <= -0.342f) delta *= skin;
                else if (x >= -0.866f && x <= -0.2588f) delta *= 0.8f;
            }
            const float projected = r + delta;
            u = int(x * projected);
            v = int(y * projected);
        }
        // DCC 0006/0f dark/mid/bright rows coincide. The extra saturation
        // pass and its ordering are inferred, separate from 0x1013bd28.
        return {uint8_t(128 + int(u*sat)), uint8_t(128 + int(v*sat))};
    }
public:
    bool apply(uint8_t *uv, size_t bytes, unsigned w, unsigned h, unsigned stride,
               unsigned camera, unsigned gain, bool cpuLine = false) {
        if (!uv || camera > 1 || gain < 256 || !w || !h || ((w|h)&1u) ||
            stride < w || uint64_t(stride)*(h/2) > bytes) return false;
        // 0x100cf1e8 calls 0x100ce068 (first knee >= input).
        const unsigned strength = gain <= 2048 ? 35 : gain <= 4096 ? 40 :
                                  gain <= 8192 ? 30 : gain <= 16384 ? 20 : 10;
        const unsigned skin = gain <= 4096 ? 15 : 10;
        // W11: Icaros 0x1013bc84, format 0x16, returns directly after
        // 0x1013bd28. The separate F7 saturation pass is NIE 1:1 z Windows.
        const float sat = cpuLine ? 1.f : windows_sat_gain(camera, gain);
        if (strength != lastStrength || skin != lastSkin || sat != lastSat) {
            for (int v=-128; v<128; ++v)
                for (int u=-128; u<128; ++u)
                    table[(v+128)*256+u+128] = map(u,v,strength/100.f,skin/100.f,sat);
            lastStrength = strength;
            lastSkin = skin;
            lastSat = sat;
        }
        // Little endian: the pair read as one number is Cb + 256*Cr, the table index.
        static_assert(sizeof(Pair) == 2 && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "NV12 pair");
        alignas(64) uint16_t block[960];
        const uint16_t *lookup = table16;
        for (unsigned j=0; j<h/2; ++j) {
            uint8_t *row = uv + size_t(j)*stride;
            // Video buffers are mapped uncached: single byte reads there cost most
            // of a frame period. Move whole blocks, look up in cached memory.
            for (unsigned i=0; i<w; i+=sizeof(block)) {
                const unsigned n = w-i < sizeof(block) ? w-i : unsigned(sizeof(block));
                talkman_block_read(block, row+i, n);
                for (unsigned k=0; k<n/2; ++k) block[k] = lookup[block[k]];
                memcpy(row+i, block, n);
            }
        }
        return true;
    }
};
#endif
