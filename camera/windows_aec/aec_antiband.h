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
 * NokiaElfsPlugIn::ConfigFlickerCancelMode (0x53a5a0): the mobile country code selects
 * 60 Hz for the countries at 0x5de930 and 50 Hz for all others.
 * re16.antiband: unset = by country, "50" / "60" = fixed, "0" = off (as before).
 *
 * NOT 1:1 with Windows: without a country code Windows reads its power line setting;
 * the port assumes 50 Hz. */
#define TALKMAN_ANTIBAND_PROPERTY "persist.vendor.camera.talkman.re16.antiband"
#define TALKMAN_ANTIBAND_MODE_OFFSET 0x14u
#define TALKMAN_ANTIBAND_INHIBIT_OFFSET 0xa8u

/* The 50 codes at 0x5de930. */
static const uint16_t talkman_antiband_60hz[50]={
 302,310,311,312,313,314,315,316,330,334,338,344,346,348,350,354,356,363,364,365,368,370,372,374,376,
 420,450,466,515,534,544,547,550,551,552,618,702,704,706,708,710,712,714,716,724,732,734,738,740,746};
/* gsm.*.numeric: "26003", ",26003" (second slot only) or "" -> country code or 0. */
static inline unsigned talkman_antiband_mcc(const char *numeric){
 while(*numeric==',')++numeric;
 unsigned mcc=0;
 for(unsigned i=0;i<5;++i){
  if(numeric[i]<'0'||numeric[i]>'9')return 0;
  if(i<3)mcc=mcc*10u+(unsigned)(numeric[i]-'0');
 }
 return mcc;
}
static inline uint32_t talkman_antiband_country(const char *network,const char *sim){
 unsigned mcc=talkman_antiband_mcc(network);
 if(!mcc)mcc=talkman_antiband_mcc(sim);
 for(unsigned i=0;i<sizeof(talkman_antiband_60hz)/sizeof(talkman_antiband_60hz[0]);++i)
  if(talkman_antiband_60hz[i]==mcc)return 2;
 return 1;
}
/* "50" -> 1, "60" -> 2, unset -> by country, anything else (including "0") -> 0. */
static inline uint32_t talkman_antiband_mode(const char *value,const char *network,const char *sim){
 if(!*value)return talkman_antiband_country(network,sim);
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
