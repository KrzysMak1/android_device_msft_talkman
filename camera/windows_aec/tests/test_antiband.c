/* Host test of aec_antiband.h (pure logic): sh run.sh */
#include <assert.h>
#include <stdio.h>
#include "../aec_antiband.h"

static uint32_t word(const uint8_t *s){uint32_t v;memcpy(&v,s+TALKMAN_ANTIBAND_MODE_OFFSET,4);return v;}

int main(void){
 assert(talkman_antiband_mode("50","31026","")==1&&talkman_antiband_mode("60","26003","")==2);
 const char *off[]={"0","1","2","5","500","60 ","auto","50hz"};
 for(unsigned i=0;i<sizeof(off)/sizeof(off[0]);++i)assert(!talkman_antiband_mode(off[i],"26003","26003"));

 /* unset: network first, then SIM, else 50 Hz */
 assert(talkman_antiband_mode("","26003","")==1&&talkman_antiband_mode("","310260","26003")==2);
 assert(talkman_antiband_mode("","","310260")==2&&talkman_antiband_mode("",",","")==1);
 assert(talkman_antiband_mode("",",302720","26003")==2&&talkman_antiband_mode("","26003,310260","")==1);
 assert(talkman_antiband_mode("","310","")==1&&talkman_antiband_mode("","x10260","74601")==2);
 for(unsigned i=1;i<50;++i)assert(talkman_antiband_60hz[i]>talkman_antiband_60hz[i-1]);

 uint8_t s[0x3ac],before[0x3ac];struct talkman_antiband a={0};
 for(unsigned i=0;i<sizeof(s);++i)s[i]=(uint8_t)(i*7+1);
 memcpy(before,s,sizeof(s));
 talkman_antiband_apply(&a,s,0);                       /* never on: not one byte changes */
 assert(!memcmp(s,before,sizeof(s))&&!a.active);
 talkman_antiband_apply(&a,s,1);
 assert(word(s)==1&&!s[TALKMAN_ANTIBAND_INHIBIT_OFFSET]&&a.active);
 talkman_antiband_apply(&a,s,2);                       /* 50 -> 60 keeps the first saved value */
 assert(word(s)==2&&a.saved==word(before));
 for(unsigned i=0;i<sizeof(s);++i)                     /* nothing else is written */
  if(!(i>=0x14&&i<0x18)&&i!=0xa8)assert(s[i]==before[i]);
 s[TALKMAN_ANTIBAND_INHIBIT_OFFSET]=1;                 /* 0x48cc5c rewrites it */
 talkman_antiband_apply(&a,s,0);
 assert(word(s)==word(before)&&s[TALKMAN_ANTIBAND_INHIBIT_OFFSET]==1&&!a.active);
 puts("aec_antiband: OK");
 return 0;
}
