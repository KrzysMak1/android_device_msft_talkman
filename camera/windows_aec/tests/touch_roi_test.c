/* Host test of touch_roi.h: native parameter parsing and BG-edge mapping. */
#include <assert.h>
#include <stdio.h>
#include "../aec_protocol.h"
#include "../touch_roi.h"

static struct talkman_touch_roi parse(uint8_t enable, int32_t x, int32_t y, int32_t w, int32_t h, int32_t weight)
{
 uint8_t p[0x64]={0};
 const int32_t v[4]={x,y,w,h};
 struct talkman_touch_roi roi;
 p[8]=enable;
 memcpy(p+0xc,v,sizeof(v));
 memcpy(p+0x60,&weight,sizeof(weight));
 talkman_touch_parse(p,&roi);
 return roi;
}

int main(void)
{
 struct talkman_touch_roi r=parse(1,100,200,300,400,1000);
 assert(r.left==100&&r.top==200&&r.width==300&&r.height==400);
 assert(!parse(0,100,200,300,400,1000).width);
 assert(!parse(1,100,200,300,400,0).width);
 assert(!parse(1,-1,200,300,400,1).width);
 assert(!parse(1,100,200,0,400,1).width);
 assert(!parse(1,100,200,300,20000,1).width);

 struct talkman_awb_grid g={.h=64,.v=48,.offset_x=16,.offset_y=8,.region_w=80,.region_h=76};
 uint16_t e[4];
 assert(talkman_touch_edges(&(struct talkman_touch_roi){116,208,300,400},&g,e));
 assert(e[0]==100&&e[1]==200&&e[2]==400&&e[3]==600);
 /* clipped to the grid on all sides */
 assert(talkman_touch_edges(&(struct talkman_touch_roi){0,0,9000,9000},&g,e));
 assert(e[0]==0&&e[1]==0&&e[2]==5120&&e[3]==3648);
 /* outside the grid or no region */
 assert(!talkman_touch_edges(&(struct talkman_touch_roi){0,0,16,500},&g,e));
 assert(!talkman_touch_edges(&(struct talkman_touch_roi){6000,100,100,100},&g,e));
 assert(!talkman_touch_edges(&(struct talkman_touch_roi){0},&g,e));

 struct talkman_windows_face_roi troi;
 assert(talkman_touch_troi(&g,(uint16_t[4]){1280,912,2560,1824},&troi));
 assert(troi.left==.25f&&troi.top==.25f&&troi.width==.25f&&troi.height==.25f&&troi.type==0&&troi.weight==0);
 assert(!talkman_touch_troi(&g,(uint16_t[4]){10,10,10,20},&troi));
 assert(!talkman_touch_present((uint16_t[4]){0}));
 assert(talkman_touch_present((uint16_t[4]){0,0,1,1}));
 puts("touch_roi: PASS");
 return 0;
}
