#ifndef TALKMAN_FLASH_INPUT_H
#define TALKMAN_FLASH_INPUT_H
#include <stdint.h>
/* ARM32 only. Own the seven normalized planes, never retain a pointer
 * into a CStatistics buffer that 493368/493a2c will reuse on the next frame. */
struct flash_reference {
 uint32_t hist[3][256], exposure[3],frame,mix;
 uint8_t grid[4][64*48];
 uint64_t time;
 uint32_t geometry[7];
};
static inline void flash_save(struct flash_reference *ref,const void *input)
{
 const uint32_t *p=input;
 for(unsigned i=0;i<3;i++){
  __builtin_memcpy(ref->hist[i],(const void *)(uintptr_t)p[i],sizeof(ref->hist[i]));
  ref->exposure[i]=p[0x88/4+i];
 }
 for(unsigned i=0;i<4;i++)
  __builtin_memcpy(ref->grid[i],(const void *)(uintptr_t)p[i==3?0x48/4:0x20/4+i],64*48);
}

/* 4942ac -> 4995c8: second (no-flash) input starts at +98.
 * 498d3c normally derives chromaticity from a spectrum. E7 supplies
 * Q8 directly at its output (2e0+7e/80), before 4ba204 calibration. */
static inline void flash_bind(struct flash_reference *ref,void *input,void *adapter,uint32_t mix)
{
 uint32_t *p=(uint32_t *)input+0x98/4;
 for(unsigned i=0;i<3;i++){
  p[i]=(uintptr_t)ref->hist[i];
  p[0x88/4+i]=ref->exposure[i];
 }
 for(unsigned i=0;i<4;i++)p[i==3?0x48/4:0x20/4+i]=(uintptr_t)ref->grid[i];
 p[0x6c/4]=64u<<16;
 p[0x70/4]=48;
 uint8_t *in=input;
 in[0x12c]=1;
 /* No spectrum. Neither endpoints nor pointers come from the client. */
 for(unsigned i=0x130;i<0x13c;i++)in[i]=0;
 uint16_t *pair=(uint16_t *)((uint8_t *)adapter+0x35e);
 pair[0]=mix&255;
 pair[1]=mix>>8;
}
#endif
