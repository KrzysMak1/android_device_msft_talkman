#ifndef TALKMAN_REGISTER_TABLE_H
#define TALKMAN_REGISTER_TABLE_H
#include <stdint.h>
#define TALKMAN_REGISTER_COUNT_MAX 17u
#define TALKMAN_PROGRAM_HISTORY_COUNT 32u
/* Exact ARM32 Clark register-array entry, including delay. */
struct talkman_register_write {uint16_t address,value;uint32_t delay;};
_Static_assert(sizeof(struct talkman_register_write)==8,"register entry ABI");
#endif
