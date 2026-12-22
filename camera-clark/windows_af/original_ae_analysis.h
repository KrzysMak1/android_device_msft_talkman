#ifndef TALKMAN_ORIGINAL_AE_ANALYSIS_H
#define TALKMAN_ORIGINAL_AE_ANALYSIS_H
#include <stdint.h>
#include <stddef.h>
/* Exact AEC adapter+194/+258 block, copied by original4891b0. This is
 * histogram analysis and result metadata, NOT a 7x7 pixel/luma array.
 * Original4ae0dc produces35 floats; the remaining56bytes are flags and
 * integer results. Preserve original constructor sentinels when unavailable.
 */
struct original_ae_analysis {
 float statistics[35];
 uint32_t valid;
 uint32_t results[13];
};
_Static_assert(offsetof(struct original_ae_analysis,valid)==0x8c,"original AE validity");
_Static_assert(sizeof(struct original_ae_analysis)==196,"original AE analysis ABI");
#endif
