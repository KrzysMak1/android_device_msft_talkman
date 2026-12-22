/* Live original-Windows 3A inputs for the ARC still path (R02).
 * Written by the original-AWB bridge in mm-qcamera-daemon each time an original
 * AWB result is really forwarded to the ISP: the complete 113-byte original
 * adapter output (consumed by the original kernel full-WB converter 48efa4) and
 * the original gamma byte curve for the same source statistics (kernel 48f41c).
 * Read by talkman-icarosd for the original Icaros Write_Results3A_AWB.
 * Seqlock: seq odd while writing. One 512-byte slot per profile (0 rear, 1 front). */
#ifndef TALKMAN_3A_LIVE_H
#define TALKMAN_3A_LIVE_H
#include <stdint.h>
#define TALKMAN_3A_LIVE_PATH "/data/vendor/camera/windows-3a-live.bin"
#define TALKMAN_3A_LIVE_MAGIC 0x4c413354u /* "T3AL" */
struct talkman_3a_live {
    uint32_t seq, magic, version, profile, frame, sequence, cct, gamma_valid;
    uint32_t gains_q8[3], reserved;
    uint64_t time_us;               /* CLOCK_MONOTONIC when forwarded */
    uint8_t compact[113], pad[3];   /* original adapter output incl. skip byte */
    uint8_t gamma[256];             /* original mono gamma byte curve */
};
_Static_assert(sizeof(struct talkman_3a_live) <= 512, "3A live slot");
#endif
