#ifndef TALKMAN_WINEIS_WARP_H
#define TALKMAN_WINEIS_WARP_H

#include <stdbool.h>
#include "talkman_wineis.h"

typedef struct {
    uint32_t width, height, input_width, input_height;
} wineis_geometry;

bool wineis_warp_geometry(const wineis_geometry *mode);
bool wineis_c2d_matrix(const wineis_geometry *mode, const float win[9], float c2d[9]);
bool wineis_warp_fresh(uint32_t stream, uint32_t frame, uint64_t published_ns,
                       uint32_t expected_stream, uint32_t expected_frame, uint64_t now_ns);
bool wineis_warp_window(const wineis_sample *samples, uint32_t count,
                        uint64_t start, uint64_t end, wineis_window *window);

#endif
