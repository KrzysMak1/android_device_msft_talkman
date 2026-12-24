#ifndef TALKMAN_AEC_ANTIBAND_H
#define TALKMAN_AEC_ANTIBAND_H
#include <stdint.h>
#include <string.h>

/* Anti-banding (mains flicker) of the original Windows AEC, re16.antiband.
 *
 * The exposure-time solver (qccamcore 0x4b0178 -> 0x4b3ff4) rounds the shutter to
 * the 10000 us (50 Hz) or 8333 us (60 Hz) grid according to CCameraSettings+0x14
 * (0 off, 1 50 Hz, 2 60 Hz, read at 0x489ad4). The port never set that field, and
 * its ISO bound makes 0x48cc5c raise settings+0xa8 (0x48d04e..0x48d05e) on every
 * frame, which switches the frequency off again. Both are written after 0x48cc5c
 * and before the AE step 0x4891b0; the ISO bound itself stays in place.
 *
 * NOT 1:1 with Windows: the frequency comes from a property, not from the app. */
#define TALKMAN_ANTIBAND_PROPERTY "persist.vendor.camera.talkman.re16.antiband"
#define TALKMAN_ANTIBAND_MODE_OFFSET 0x14u
#define TALKMAN_ANTIBAND_INHIBIT_OFFSET 0xa8u

/* "50" -> 1, "60" -> 2, anything else (including "0" and unset) -> 0. */
static inline uint32_t talkman_antiband_mode(const char *value){
 if(!strcmp(value,"50"))return 1;
 if(!strcmp(value,"60"))return 2;
 return 0;
}
struct talkman_antiband {uint32_t saved;unsigned active;};
/* mode 0 leaves the block untouched, except that switching off restores the
 * frequency word once. 0x48cc5c rebuilds the +0xa8 byte itself on every frame. */
static inline void talkman_antiband_apply(struct talkman_antiband *a,uint8_t *settings,uint32_t mode){
 if(mode){
  if(!a->active){memcpy(&a->saved,settings+TALKMAN_ANTIBAND_MODE_OFFSET,4);a->active=1;}
  memcpy(settings+TALKMAN_ANTIBAND_MODE_OFFSET,&mode,4);
  settings[TALKMAN_ANTIBAND_INHIBIT_OFFSET]=0;
 }else if(a->active){
  memcpy(settings+TALKMAN_ANTIBAND_MODE_OFFSET,&a->saved,4);a->active=0;
 }
}
#endif
