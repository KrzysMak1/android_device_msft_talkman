#ifndef TALKMAN_AF_CAF_CONTROLS_H
#define TALKMAN_AF_CAF_CONTROLS_H

#include <stdint.h>

/* NIPS3A control bytes (Run3A 0x4526e6..0x452716 from config+0x3c): bit0
 * HalfPress, bit1 FullPress, bit2 VideoCapture, mutually exclusive. Continuous
 * AF only ever reports VideoCapture, and only while the opt-in video CAF
 * (persist.camera.talkman.afvideocaf) is on; begin() and every BF frame must
 * agree, or the controller sees a mode change mid-session. */
static inline uint32_t af_caf_controls(uint32_t runmode, int video_enabled)
{
    return runmode == 2 && video_enabled ? 4u : 0u;
}

#endif
