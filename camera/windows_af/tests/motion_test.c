/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include <stdio.h>
#include "../af_motion.h"

static const char *mode;
int __system_property_get(const char *name,char *value)
{
 assert(!strcmp(name,"persist.vendor.camera.talkman.re16.afmotion"));
 return sprintf(value,"%s",mode);
}

int main(void)
{
 static const char *const options[]={"","0","10","1"};
 for(unsigned opt=0;opt<4;++opt)for(unsigned photo=0;photo<=2;photo+=2)
  for(unsigned before=0;before<4;++before)for(unsigned after=0;after<4;++after){
   uint8_t settings[0x3ac]={0};
   struct af_request q={.mode=1,.flags=before<<3,.motion={{1,2,3},{4,5,6}}};
   mode=options[opt];
   af_bind_motion(settings,&q);
   q.mode=photo;
   q.flags=after<<3;
   q.motion[0][1]=-2;
   q.motion[1][2]=-6;
   af_bind_motion(settings,&q);
   unsigned expected=opt==3?after:before;
   assert(settings[0x358]==(expected&1)&&settings[0x368]==(expected>>1));
   assert(fwrite(settings,1,sizeof(settings),stdout)==sizeof(settings));
  }
}

