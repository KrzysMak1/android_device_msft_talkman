#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "../talkman_arc_cover.h"

static void is(struct talkman_cover c,int reference,int rendered)
{
 assert(c.reference==reference&&c.rendered==rendered);
}

int main(void)
{
 assert(talkman_cover_mode("1")==1&&talkman_cover_mode("2")==2);
 assert(!talkman_cover_mode("")&&!talkman_cover_mode("0")&&!talkman_cover_mode("3")&&
        !talkman_cover_mode("12")&&!talkman_cover_mode(0));

 /* HDRCover: each threshold on and just above the limit. */
 is(talkman_cover_hdr(220,100,.15f,.1f,0,0,0),100,0);
 is(talkman_cover_hdr(221,100,.15f,.1f,0,0,0),0,100);
 is(talkman_cover_hdr(220,100,nextafterf(.15f,1),.1f,0,0,0),0,100);
 is(talkman_cover_hdr(220,100,.15f,nextafterf(.1f,1),0,0,0),0,100);
 is(talkman_cover_hdr(50,200,0,0,1,.5f,0),100,0);        /* the face does not matter here */
 is(talkman_cover_hdr(221,100,0,0,1,.02f,0),0,100);
 is(talkman_cover_hdr(221,100,0,0,1,nextafterf(.02f,1),0),40,60);
 is(talkman_cover_hdr(221,100,0,0,0,.5f,0),0,100);
 is(talkman_cover_hdr(221,100,NAN,NAN,0,0,0),0,100);
 is(talkman_cover_hdr(220,100,NAN,NAN,0,0,0),100,0);     /* unordered passes both area checks */
 is(talkman_cover_hdr(221,100,0,0,1,NAN,0),0,100);
 is(talkman_cover_hdr(1023,0,1,1,1,.5f,1),100,0);        /* high quality sensor: EV0 */

 is(talkman_cover_fnf(0),50,50);
 is(talkman_cover_fnf(1),100,0);

 assert(talkman_cover_q7(40)==51&&talkman_cover_q7(60)==77&&talkman_cover_q7(50)==64&&
        talkman_cover_q7(100)==128&&!talkman_cover_q7(0));

 uint8_t dst[6]={0,255,1,1,100,3},ref[6]={0,255,0,1,200,0};
 talkman_cover_blend(dst,ref,5,talkman_cover_fnf(0));
 /* terms rounded separately: 255 -> 128+128 saturates, 1+1 -> 1+1. The sixth byte is outside. */
 assert(dst[0]==0&&dst[1]==255&&dst[2]==1&&dst[3]==2&&dst[4]==150&&dst[5]==3);
 uint8_t d2[1]={200},r2[1]={100};
 talkman_cover_blend(d2,r2,1,(struct talkman_cover){40,60});
 assert(d2[0]==160); /* (200*77+64)>>7 = 120, (100*51+64)>>7 = 40 */
 puts("arc cover: PASS");
 return 0;
}
