#ifndef TALKMAN_ARC_RAW_STATS_H
#define TALKMAN_ARC_RAW_STATS_H
#include "talkman_arc_protocol.h"
#include "talkman_arc_hal_lsc.h"
#include "../windows_awb/awb_protocol.h"
#define ARC_RAW_LSC_PROP "persist.vendor.camera.talkman.re16.arcrawlsc"

/* The Windows packet enum is not the Android CFA enum. DNG 33422 and
 * the two green phases of the archived RAWs give rear RGGB, front GRBG. */
static inline int arc_raw_valid(unsigned camera, const uint32_t h[14])
{
    return h[0]==TALKMAN_ARC_PACKET_MAGIC && h[1]==2 &&
        talkman_arc_lsc_geometry(camera,h[2],h[3]) && h[4]==2*h[2] &&
        h[5]==10 && h[6]==(camera?1u:2u) && h[7] && h[7]<=32000000 &&
        h[9]==h[3]*h[4] && (h[10]||h[11]) && h[12]>=256 &&
        h[12]<=(camera?4096u:2048u) && h[13]>=256 && h[13]<=65535 &&
        ((h[12]*h[13])>>8)<=65535;
}

/* NIE 1:1 z Windows: reconstruct centered BG/BHIST from the very RAW
 * being fed. No preview frame, ISP mesh or previously solved CCT. */
static inline int arc_bg(unsigned camera,const uint32_t h[14],const uint16_t *raw,
                         const uint16_t black[4],struct talkman_awb_request *q)
{
    if (!arc_raw_valid(camera,h)) return 0;
    memset(q,0,sizeof(*q));
    q->magic=TALKMAN_AWB_MAGIC;
    q->version=TALKMAN_AWB_VERSION;
    q->sequence=q->frame=1; /* isolated single-frame adapter */
    q->exposure_us=h[7]; q->analog_q8=h[12]; q->digital_q8=h[13];
    q->preview_control=1;
    struct talkman_awb_grid *g=&q->grid;
    const unsigned w=h[2],rw=w/128,rh=h[3]/96;
    g->h=64; g->v=48; g->region_w=rw*2; g->region_h=rh*2; g->pixels=rw*rh*4;
    g->offset_x=((w-128*rw)/2)&~1u;
    g->offset_y=((h[3]-96*rh)/2)&~1u;
    /* BG lanes are R,B,Gr,Gb. The stock linearization output is R,Gr,Gb,B. */
    const unsigned offset[]={camera, w+1-camera, 1-camera, w+camera};
    const unsigned pedestal[]={black[0],black[3],black[1],black[2]};
    for(unsigned c=0;c<4;c++){
        g->maximum[c]=255;
        for(unsigned y=0;y<48;y++) for(unsigned x=0;x<64;x++){
            unsigned sum=0;
            const uint16_t *start=raw+(g->offset_y+2*y*rh)*w+g->offset_x+2*x*rw+offset[c];
            for(unsigned j=0;j<rh;j++) for(unsigned i=0;i<rw;i++){
                unsigned v=start[2*j*w+2*i];
                if(v>1023)return 0;
                v=v>pedestal[c]?(v-pedestal[c])>>2:0;
                sum+=v;
                ++q->histogram[c][v];
            }
            g->sum[c][y*64+x]=sum;
            g->count[c][y*64+x]=rw*rh;
        }
    }
    return 1;
}

/* Reverse the F1b worker's wire permutation, not the physical RAW tile.
 * qccamcore+5c: R,Gr,B,Gb at +2c,+30,+34,+38. */
static inline int arc_grid_pack(unsigned camera,const float planes[884],float map[884])
{
    if(camera>1)return 0;
    const unsigned index[]={0,camera?1u:3u,camera?3u:1u,2};
    for(unsigned i=0;i<221;i++)for(unsigned c=0;c<4;c++){
        float v=planes[index[c]*221+i];
        if(!(v>=1.f && v<8.f))return 0;
        map[i*4+c]=v;
    }
    return 1;
}
#endif
