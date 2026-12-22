#ifndef TALKMAN_AF_LENS_COMMAND_H
#define TALKMAN_AF_LENS_COMMAND_H
#include "native_af_abi.h"
#include "af_lens_range.h"
typedef int (*talkman_native_move_cb)(void *,int32_t);
/* The normalized Clark index increases toward infinity.  It is mapped onto
 * this unit's own lens range (af_lens_range.h; 621..1481 only by default). */
static inline uint32_t talkman_af_dac_from_index(uint32_t index)
{
 return talkman_af_range_dac_from_index(index);
}

static inline uint32_t talkman_af_index_from_dac(uint32_t dac)
{
 return talkman_af_range_index_from_dac(dac);
}

/* Deliver a physical owner-calibrated DAC through the original MCT callback.
 * Failure is returned to the controller; never invent completed lens feedback.
 * Native af_util_move_lens_done's DAC branch ignores callback failure, so it
 * must NOT be used to acknowledge original Windows direct-DAC requests.
 */
static inline int talkman_af_send_physical(talkman_native_move_cb callback,
 int32_t port,uint32_t camera_id,uint32_t frame,uint32_t current_index,
 uint32_t physical,uint32_t settling_ms){
 if(!callback||!port||!talkman_af_dac_in_range(physical)||settling_ms>50||current_index>999)return -1;
 uint32_t output[0xc90/4]={0};output[0]=frame;output[1]=1;output[2]=16;
 struct talkman_native_af_move *move=(void *)((uint8_t *)output+0x3c);
 move->move=1;move->current_index=current_index;move->use_dac=1;
 move->position[0]=(uint16_t)physical;move->delay_us[0]=(uint16_t)(settling_ms*1000);move->intervals=1;
 output[0xc8c/4]=camera_id;
 return callback(output,port)==1?0:-2;
}
#endif
