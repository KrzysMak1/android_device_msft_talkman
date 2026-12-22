#ifndef TALKMAN_ORIGINAL_HISTOGRAM_PROTOCOL_H
#define TALKMAN_ORIGINAL_HISTOGRAM_PROTOCOL_H
#include <stdint.h>
/* Parsed ISP44 channel order. No raw driver/ION pointers cross the socket. */
struct original_histogram_request {uint32_t response_red,response_blue;uint32_t bins[4][256];};
_Static_assert(sizeof(struct original_histogram_request)==4104,"histogram wire ABI");
#endif
