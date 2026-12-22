#ifndef TALKMAN_MICOPT_FRAME_H
#define TALKMAN_MICOPT_FRAME_H
#include "aec_protocol.h"
#include "../windows_gamma/windows_la40_pack.h"
#include <string.h>

/* Request magic negotiates the longer reply independently of face/ROI version.
 * One SOCK_SEQPACKET record. No file or second, racing lookup. */
#define TALKMAN_AEC_FRAME_MAGIC 0x32454157u
#define TALKMAN_LA40_FRAME_PROP "persist.vendor.camera.talkman.re16.la40frame"
struct talkman_micopt_lut { uint32_t present; uint8_t bytes[256]; };
struct talkman_micopt_packet {
    struct talkman_aec_reply ae;
    struct talkman_micopt_lut lut;
    uint32_t reserved;
};
_Static_assert(sizeof(struct talkman_micopt_packet)==544,"AE + ContrastLUTY");
struct talkman_micopt_slot {
    uint64_t epoch;
    uint32_t generation, sequence, sof;
    struct talkman_re16_la40_lut snap;
};
struct talkman_micopt_ring { struct talkman_micopt_slot slots[8]; };

/* Both operations are serialized by the AEC state lock. One statistics
 * result can legitimately be selected on multiple different native SOFs. */
static inline int micopt_select(struct talkman_micopt_ring *ring,
    const struct talkman_aec_reply *r, const struct talkman_micopt_lut *lut,
    uint32_t session, uint32_t sof, uint64_t stats_us)
{
    if (!session || !sof || !stats_us || r->magic!=TALKMAN_AEC_MAGIC || r->status ||
        !r->frame || r->profile>1 || !r->sequence || !r->epoch || !r->generation ||
        (int32_t)(sof-r->frame)<0 || lut->present!=1) return 0;
    struct talkman_micopt_slot *s=&ring->slots[sof%8];
    *s=(struct talkman_micopt_slot){
        .epoch=r->epoch,.generation=r->generation,.sequence=r->sequence,.sof=sof,
        .snap={.version=TALKMAN_RE16_LA40_LUT_VERSION,.profile=r->profile,
               .session=session,.frame=r->frame,.mono_us=stats_us,.source=3,.tone_index=-1}};
    memcpy(s->snap.lut_y,lut->bytes,sizeof(s->snap.lut_y));
    return 1;
}
static inline int micopt_match(const struct talkman_micopt_ring *ring,
    uint32_t profile, uint32_t session, uint64_t epoch, uint32_t generation,
    uint32_t sof, uint64_t pix_us, uint64_t now, struct talkman_re16_la40_lut *out)
{
    const struct talkman_micopt_slot *s=&ring->slots[sof%8];
    if (!sof || s->sof!=sof || s->epoch!=epoch || s->generation!=generation ||
        s->snap.session!=session || s->snap.profile!=profile || !s->sequence ||
        !pix_us || now<pix_us || now-pix_us>250000u ||
        now<s->snap.mono_us || now-s->snap.mono_us>250000u) return 0;
    *out=s->snap;
    return 1;
}
#endif
