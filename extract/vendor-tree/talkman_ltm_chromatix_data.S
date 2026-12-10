/* SPDX-License-Identifier: Apache-2.0
 * Original talkman code. The chromatix block it adjusts is Motorola Clark mm-camera tuning data;
 * it is not stored here but pulled in at build time with .incbin from the extracted
 * proprietary/vendor/lib/libchromatix_mot_imx230_*.so (see docs/EXTRACT.md). */
/* The pinned ARM32 ELF's load_chromatix returns VA 0x4004 (.data).
 * No relocations touch the 0xe854-byte block starting at file offset 0x3004. */
    .data
    .balign 4
    .global talkman_chromatix_data
    .hidden talkman_chromatix_data
talkman_chromatix_data:
    .incbin TALKMAN_CHROMATIX_FILE, 0x3004, 0xe854
    .section .note.GNU-stack,"",%progbits
