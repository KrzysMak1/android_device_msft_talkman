/* SPDX-License-Identifier: Apache-2.0
 * Original talkman code. The chromatix block it adjusts is Motorola Clark mm-camera tuning data;
 * it is not stored here but pulled in at build time with .incbin from the extracted
 * proprietary/vendor/lib/libchromatix_mot_imx230_*.so (see docs/EXTRACT.md). */
/* The Clark ARM32 CPP providers return .data+4 from load_chromatix. */
    .data
    .balign 4
    .global talkman_cpp_chromatix_data
    .hidden talkman_cpp_chromatix_data
talkman_cpp_chromatix_data:
    .incbin TALKMAN_CPP_FILE, 0x3004, 0x884c
    .size talkman_cpp_chromatix_data, .-talkman_cpp_chromatix_data
    .section .note.GNU-stack,"",%progbits
