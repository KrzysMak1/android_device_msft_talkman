/* The visible picture ("cover") of a Windows HDR / flash-no-flash shot.
 * Weights: Microsoft.CameraApp.Native.dll 0x100826d0 (configurations HDRCover and FnFCover),
 * writers 0x100818f0 (HDR) and 0x10080c24 (FnF). Mixer: Icaros.dll Arc.Blender, 0x1015a728
 * and its NEON kernel 0x1015aa8c, a per-byte weighted sum of the NV12 planes.
 * Pure functions: no I/O, host testable. */
#ifndef TALKMAN_ARC_COVER_H
#define TALKMAN_ARC_COVER_H
#include <stddef.h>
#include <stdint.h>

#define TALKMAN_ARC_COVER_PROP "persist.vendor.camera.talkman.re16.cover"

/* Percent, always adding up to 100. reference = the reference frame, rendered = Natural/FnF. */
struct talkman_cover { uint8_t reference, rendered; };

/* Windows ImageGenerationConfiguration flags, set by the closed application layer; their values
 * on a Lumia 950 are not known, so the property selects them:
 * 1 = both clear: HDRCover / FnFCover blends;
 * 2 = both set (IsRunningOnHighQualityImgSensorDevice, IsRichCaptureAutoModeSupported):
 *     the HDR and FnF covers are the reference frame. */
static inline int talkman_cover_mode(const char *value)
{
 return value&&(value[0]=='1'||value[0]=='2')&&!value[1]?value[0]-'0':0;
}

/* OPS.AEC.NF.{P90Index,Average,UnderExpAreaPct,OverExpAreaPct} and AWB.FaceROI[0].AreaPct.
 * The comparisons keep the unordered (NaN) behaviour of the original VFP branches. */
static inline struct talkman_cover talkman_cover_hdr(int32_t p90,int32_t average,float under,
 float over,int32_t face_count,float face_area,int high_quality_sensor)
{
 struct talkman_cover c={100,0};
 /* With this flag Windows saves EV0 and does not run the HDRCover blend at all. */
 if(high_quality_sensor)return c;
 if((int32_t)((uint32_t)p90-(uint32_t)average)<=120&&!(under>0.15f)&&!(over>0.1f))return c;
 if(face_count>=1&&face_area>0.02f){c.reference=40;c.rendered=60;return c;}
 c.reference=0;c.rendered=100;return c;
}

static inline struct talkman_cover talkman_cover_fnf(int rich_capture_auto)
{
 struct talkman_cover c={50,50};
 if(rich_capture_auto){c.reference=100;c.rendered=0;}
 return c;
}

/* Percent to the Q7 factor of the original. */
static inline uint32_t talkman_cover_q7(uint32_t percent){return (percent*128u+50u)/100u;}

/* dst = sat(round(dst*wd) + round(reference*wr)); each term is rounded on its own, as in the
 * original. Call only with both weights in 1..99; 0 and 100 need no arithmetic. */
static inline void talkman_cover_blend(uint8_t *dst,const uint8_t *reference,size_t bytes,
 struct talkman_cover c)
{
 const uint32_t wd=talkman_cover_q7(c.rendered),wr=talkman_cover_q7(c.reference);
 for(size_t i=0;i<bytes;i++){
  const uint32_t v=((dst[i]*wd+64u)>>7)+((reference[i]*wr+64u)>>7);
  dst[i]=(uint8_t)(v>255u?255u:v);
 }
}
#endif
