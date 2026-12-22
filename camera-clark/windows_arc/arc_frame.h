#ifndef TALKMAN_ARC_FRAME_H
#define TALKMAN_ARC_FRAME_H
#include "talkman_arc_protocol.h"
#include "talkman_arc_hal_lsc.h"

#define ARC_FRAME_PROP "persist.vendor.camera.talkman.re16.arcframe3a"
#define ARC_FRAME_MAGIC 0x31463341u /* A3F1 */
enum { ARC_FRAME_SLOTS=16 };
/* F1b socket, separate length and type. HAL and ARC use the same ARM ABI. */
struct arc_frame {
    uint64_t raw_ns, exposure_ns;
    uint32_t magic, camera, frame, iso, ag, dg, registers, reserved;
};
typedef char arc_frame_size_check[sizeof(struct arc_frame)==48?1:-1];

static inline int arc_frame_valid(const struct arc_frame *f)
{
    return f->magic==ARC_FRAME_MAGIC && !f->reserved && f->registers<=1 &&
        f->camera<=1 && f->frame && f->raw_ns && f->exposure_ns>=500 &&
        f->exposure_ns<=32000000000ULL && f->iso>=50 && f->iso<=51200 &&
        f->ag>=256 && f->ag<=2048 && f->dg>=256 && f->dg<=(f->camera?511u:4057u);
}

/* Never pick the newest sample or borrow a preview result. The application
 * rounds SENSOR_EXPOSURE_TIME to us in word 7, and packs EV/WB into word 8. */
static inline int arc_frame_match(const struct arc_frame *frames,unsigned n,unsigned camera,
                                   const uint32_t h[14],struct arc_frame *out,uint32_t *isp)
{
    if(h[0]!=TALKMAN_ARC_PACKET_MAGIC||h[1]!=2||!talkman_arc_lsc_geometry(camera,h[2],h[3])||
       h[4]!=2*h[2]||h[5]!=10||h[6]!=(camera?1u:2u)||h[9]!=h[4]*h[3]||h[12]||h[13])return 0;
    uint64_t ts=((uint64_t)h[11]<<32)|h[10];
    const struct arc_frame *f=NULL;
    for(unsigned i=0;i<n;++i){
        if(frames[i].raw_ns!=ts||frames[i].camera!=camera)continue;
        if(!arc_frame_valid(frames+i)||(f&&memcmp(f,frames+i,sizeof *f)))return 0;
        f=frames+i;
    }
    if(!f||f->iso!=TALKMAN_ARC_W8_ISO(h[8])||(f->exposure_ns+500)/1000!=h[7])return 0;
    /* NIE 1:1 z Windows. Clark reports total ISO on a base of 50. Only
     * the residual after both sensor gains belongs to ISPPreStats. */
    const uint64_t divisor=50ull*f->ag*f->dg;
    uint64_t q=((uint64_t)f->iso*256*256*256+divisor/2)/divisor;
    if(q>65535)return 0;
    *isp=q<256?256:(uint32_t)q;
    *out=*f;
    return 1;
}
#endif
