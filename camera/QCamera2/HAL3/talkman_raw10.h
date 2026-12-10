#ifndef TALKMAN_RAW10_H
#define TALKMAN_RAW10_H
#include <stdint.h>
/* MIPI CSI-2 RAW10: four MSB bytes, then four disjoint two-bit fields.
 * Cache the entire group before in-place expansion overwrites its shared byte. */
static inline void talkman_mipi10_group(const uint8_t packed[5],uint16_t out[4]){
 uint8_t b[5];for(unsigned i=0;i<5;i++)b[i]=packed[i];
 for(unsigned i=0;i<4;i++)out[i]=((uint16_t)b[i]<<2)|((b[4]>>(2*i))&3);
}
/* Caller supplies the same camera-owned allocation/strides as the original
 * HAL converter. No allocation, black subtraction, scaling or image tuning. */
static inline void talkman_mipi10_rows(uint8_t *buffer,uint32_t width,uint32_t height,
 uint32_t packed_stride_bytes,uint32_t raw16_stride_pixels){
 if(!buffer||!width||!height)return;
 uint16_t *out=(uint16_t *)buffer;
 for(int32_t y=(int32_t)height-1;y>=0;y--){
  const uint8_t *row=buffer+(uint32_t)y*packed_stride_bytes;
  for(int32_t x=(int32_t)((width-1)/4*4);x>=0;x-=4){
   uint16_t pixels[4];talkman_mipi10_group(row+(uint32_t)x/4*5,pixels);
   for(int i=3;i>=0;i--)if((uint32_t)x+(uint32_t)i<width)out[(uint32_t)y*raw16_stride_pixels+(uint32_t)x+(uint32_t)i]=pixels[i];
  }
 }
}
#endif
