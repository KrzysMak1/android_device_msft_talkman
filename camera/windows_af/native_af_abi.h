#ifndef TALKMAN_NATIVE_AF_ABI_H
#define TALKMAN_NATIVE_AF_ABI_H
#include <stddef.h>
#include <stdint.h>
/* Exact consumer and producer ABI, including the configuration generation
 * copied by isp_pipeline44_parser_bf_stats (+0xb58 -> BF+0). */
struct talkman_bf_frame {
 uint32_t config_id,h,v;uint8_t use_max,pad[3];
 uint32_t sum[4][252];uint64_t sharp[4][252];uint32_t count[4][252];
};
_Static_assert(offsetof(struct talkman_bf_frame,sum[2])==0x7f0,"real Gr sum ABI");
_Static_assert(offsetof(struct talkman_bf_frame,sharp[2])==0x1f90,"real Gr FV ABI");
_Static_assert(offsetof(struct talkman_bf_frame,count[2])==0x3730,"real Gr count ABI");
_Static_assert(sizeof(struct talkman_bf_frame)==0x3f10,"real native BF prefix");
/* Native move callback has an additional cur_pos word and 47 entries, unlike
 * either public header. Consumer loads use_dac+0x10, pos+0x14, delay+0x72,
 * intervals+0xd0, and copies exactly0xd4 bytes. */
struct talkman_native_af_move {
 uint32_t move,direction,steps,current_index,use_dac;
 uint16_t position[47],delay_us[47],intervals,pad;
};
_Static_assert(sizeof(struct talkman_native_af_move)==0xd4,"actual lens callback ABI");
_Static_assert(offsetof(struct talkman_native_af_move,delay_us)==0x72,"actual delay offset");
_Static_assert(offsetof(struct talkman_native_af_move,intervals)==0xd0,"actual count offset");
#endif
