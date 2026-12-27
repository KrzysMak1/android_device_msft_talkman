/* SPDX-License-Identifier: Apache-2.0 */
#ifndef TALKMAN_AF_MOTION_H
#define TALKMAN_AF_MOTION_H

#include <string.h>
#include <sys/system_properties.h>
#include "af_protocol.h"

static inline void af_bind_motion(uint8_t *settings,const struct af_request *q)
{
 /* 0x48d610 replaces both derived slots, including the validity bytes.
  * A photo request must not inherit valid motion from the previous CAF.
  * NOT 1:1 with Windows. Only the two validated wire inputs are available. */
 char value[PROP_VALUE_MAX]={0};
 int source=q->mode==1||
     (__system_property_get("persist.vendor.camera.talkman.re16.afmotion",value)==1&&value[0]=='1');
 uint8_t *motion=settings+(source?0x358:0x110);
 for(unsigned k=0;k<2;++k){
  uint8_t *slot=motion+k*0x10;
  *slot=!!(q->flags&(TALKMAN_AF_ACCEL_VALID<<k));
  if(*slot)memcpy(slot+4,q->motion[k],sizeof(q->motion[k]));
 }
}
#endif
