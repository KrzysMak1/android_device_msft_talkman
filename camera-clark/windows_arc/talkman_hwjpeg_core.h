/* E8: pure logic of talkman-hwjpeg / the v8 handler of talkman-icarosd, kept free of Android and OMX so the
 * host test (E8-hw-jpeg/tests) compiles and fuzzes exactly this code. */
#ifndef TALKMAN_HWJPEG_CORE_H
#define TALKMAN_HWJPEG_CORE_H
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include "talkman_hwjpeg_protocol.h"

struct hwj_geometry {
  uint32_t stride, scanline, len_y, len_uv, frame_len;
};

static inline uint32_t hwj_align(uint32_t v, uint32_t a) { return (v + a - 1u) / a * a; }

/* Source buffer geometry of the HAL snapshot stream (mm_stream_calc_offset_snapshot on this device:
 * stride and scanline padded to 64, CbCr plane scanline/2, frame length padded to 4 KiB), i.e. the layout
 * the JPEG engine already encodes on the normal camera path. */
static inline void hwj_geometry(uint32_t w, uint32_t h, struct hwj_geometry *g)
{
  g->stride = hwj_align(w, 64);
  g->scanline = hwj_align(h, 64);
  g->len_y = g->stride * g->scanline;
  g->len_uv = g->stride * (g->scanline / 2);
  g->frame_len = hwj_align(g->len_y + g->len_uv, 4096);
}

/* 0 = valid. src_size = size of the NV12 memfd. Checked twice: by icarosd (untrusted app input) and by
 * the helper. */
static inline int hwj_check_params(const struct talkman_hwjpeg_params *p, uint64_t src_size)
{
  if (p->magic != TALKMAN_HWJPEG_MAGIC || p->version != 2u || p->flags != 0u) return 1;
  if (p->src_w < 64u || p->src_h < 64u || p->src_w > 8192u || p->src_h > 8192u ||
      ((p->src_w | p->src_h) & 1u)) return 2;
  if ((uint64_t)p->src_offset + (uint64_t)p->src_w * p->src_h * 3u / 2u > src_size) return 3;
  if (p->win_w < 64u || p->win_h < 64u || ((p->left | p->top | p->win_w | p->win_h) & 1u)) return 4;
  if ((uint64_t)p->left + p->win_w > p->src_w || (uint64_t)p->top + p->win_h > p->src_h) return 5;
  if ((uint64_t)p->win_w * p->win_h > 24u * 1024u * 1024u) return 6;
  if (p->quality < 50u || p->quality > 100u) return 7;
  if (p->dst_w < 64u || p->dst_h < 64u || ((p->dst_w | p->dst_h) & 1u) ||
      (uint64_t)p->dst_w * p->dst_h > 24u * 1024u * 1024u) return 8;
  if (p->dst_w != p->win_w || p->dst_h != p->win_h) {
    const uint64_t m = TALKMAN_HWJPEG_SCALE_MAX;
    const int down = p->win_w >= p->dst_w && p->win_h >= p->dst_h;
    const int up = p->win_w <= p->dst_w && p->win_h <= p->dst_h;
    if (!down && !up) return 9; /* one axis larger, the other smaller */
    if ((uint64_t)p->win_w > m * p->dst_w || (uint64_t)p->dst_w > m * p->win_w ||
        (uint64_t)p->win_h > m * p->dst_h || (uint64_t)p->dst_h > m * p->win_h) return 10;
  }
  return 0;
}

typedef ssize_t (*hwj_read_fn)(void *ctx, void *buf, size_t n, uint64_t off);

/* Copies the window of the tightly packed NV12 frame into dst laid out as in hwj_geometry (Y rows of
 * stride bytes, the CbCr plane right behind the Y plane). Part `part` of `nparts` (row bands, boundaries even) so
 * several threads can fill one buffer; part 0 of 1 = everything. 0 = ok. */
static inline int hwj_copy_part(hwj_read_fn rd, void *ctx, const struct talkman_hwjpeg_params *p,
                                uint8_t *dst, const struct hwj_geometry *g, unsigned part, unsigned nparts)
{
  const uint64_t frame = p->src_offset;
  const uint32_t y0 = (uint32_t)((uint64_t)p->win_h * part / nparts) & ~1u;
  const uint32_t y1 = part + 1u == nparts ? p->win_h : (uint32_t)((uint64_t)p->win_h * (part + 1u) / nparts) & ~1u;
  for (uint32_t r = y0; r < y1; r++) {
    uint64_t off = frame + (uint64_t)(p->top + r) * p->src_w + p->left;
    if (rd(ctx, dst + (size_t)r * g->stride, p->win_w, off) != (ssize_t)p->win_w) return 1;
  }
  const uint64_t uv = frame + (uint64_t)p->src_w * p->src_h;
  for (uint32_t r = y0 / 2u; r < y1 / 2u; r++) {
    uint64_t off = uv + (uint64_t)(p->top / 2u + r) * p->src_w + p->left;
    if (rd(ctx, dst + g->len_y + (size_t)r * g->stride, p->win_w, off) != (ssize_t)p->win_w) return 2;
  }
  return 0;
}

static inline int hwj_copy_window(hwj_read_fn rd, void *ctx, const struct talkman_hwjpeg_params *p,
                                  uint8_t *dst, const struct hwj_geometry *g)
{
  return hwj_copy_part(rd, ctx, p, dst, g, 0, 1);
}

/* Size from the first SOF0/SOF1 of a JPEG; 0 = not found. */
static inline int hwj_jpeg_dims(const uint8_t *b, size_t n, uint32_t *w, uint32_t *h)
{
  size_t i = 2;
  if (n < 4u || b[0] != 0xffu || b[1] != 0xd8u) return 0;
  while (i + 4u <= n) {
    if (b[i] != 0xffu) { i++; continue; }
    const unsigned m = b[i + 1u];
    if (m == 0xffu) { i++; continue; }
    if (m == 0xd8u || m == 0x01u || (m >= 0xd0u && m <= 0xd7u)) { i += 2; continue; }
    if (m == 0xdau) return 0; /* scan data reached without a SOF */
    const size_t len = ((size_t)b[i + 2u] << 8) | b[i + 3u];
    if ((m == 0xc0u || m == 0xc1u) && len >= 8u && i + 9u <= n) {
      *h = ((uint32_t)b[i + 5u] << 8) | b[i + 6u];
      *w = ((uint32_t)b[i + 7u] << 8) | b[i + 8u];
      return 1;
    }
    i += 2u + len;
  }
  return 0;
}

/* Length of a complete baseline JPEG in b[0..n): SOI at 0 and EOI within the last 32 bytes (the engine may
 * pad); returns 0 if it is not one. */
static inline size_t hwj_jpeg_len(const uint8_t *b, size_t n)
{
  if (n < 4u || b[0] != 0xffu || b[1] != 0xd8u) return 0;
  size_t i = n - 2u, lim = n > 34u ? n - 34u : 0u;
  for (;; i--) {
    if (b[i] == 0xffu && b[i + 1u] == 0xd9u) return i + 2u;
    if (i == lim) break;
  }
  return 0;
}
#endif
