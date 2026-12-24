#ifndef TALKMAN_BLOCKREAD_H
#define TALKMAN_BLOCKREAD_H
#include <cstddef>
#include <cstdint>
#include <cstring>

/* Read from a camera buffer that may be mapped uncached (video streams are).
 * There every load goes to DRAM; 64-byte loads are about ten times faster than
 * memcpy on the Cortex-A53 cores (4.3 ms instead of 50 ms for 1 MB). */
static inline void talkman_block_read(void *to, const void *from, size_t bytes)
{
    uint8_t *d = static_cast<uint8_t *>(to);
    const uint8_t *s = static_cast<const uint8_t *>(from);
#if defined(__arm__) && defined(__ARM_NEON)
    if (!((reinterpret_cast<uintptr_t>(s) | reinterpret_cast<uintptr_t>(d)) & 3u)) {
        for (; bytes >= 64; bytes -= 64)
            __asm__ volatile("vldmia %0!, {d0-d7}\n\tvstmia %1!, {d0-d7}"
                             : "+r"(s), "+r"(d) :
                             : "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "memory");
    }
#endif
    memcpy(d, s, bytes);
}
#endif
