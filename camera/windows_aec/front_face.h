#ifndef TALKMAN_AEC_FRONT_FACE_H
#define TALKMAN_AEC_FRONT_FACE_H

#include <stdint.h>
#include <string.h>

#include "aec_protocol.h"

#define TALKMAN_FACE_LIMIT 7u
#define TALKMAN_FACE_MAX_AGE_US 250000u
#define TALKMAN_FACE_MAX_DIMENSION 8192u
#define TALKMAN_FACE_TRACK_PROP "persist.vendor.camera.talkman.re16.facetrack"

struct talkman_face_box {
 uint32_t x, y, w, h;
};

struct talkman_front_face {
 struct talkman_face_box box;
 uint32_t previous_x, previous_y;
 uint64_t event_us;
};

struct talkman_face_geometry {
 struct talkman_face_box vfe;
 uint32_t output_w, output_h;
};

static inline int talkman_face_inside(const struct talkman_face_box *box,
 const struct talkman_face_box *crop)
{
 return box->w && box->h && box->x >= crop->x && box->y >= crop->y &&
        box->w <= crop->w && box->h <= crop->h &&
        box->x - crop->x <= crop->w - box->w && box->y - crop->y <= crop->h - box->h;
}

/* LumiaDeviceMFT 0x1002ac90 retains the previous center for ranking.
 * NOT 1:1 with Windows. Clark loss/reset events delimit tracking here.
 * The age limit on actual metering remains independent of this bonus. */
static inline void talkman_front_face_select(struct talkman_front_face *face,
 const struct talkman_face_box *boxes, uint32_t count,
 const struct talkman_face_geometry *geometry, uint64_t now, int retain_center)
{
 uint32_t weights[TALKMAN_FACE_LIMIT] = {0};
 if (count > TALKMAN_FACE_LIMIT ||
     !geometry->output_w || geometry->output_w > TALKMAN_FACE_MAX_DIMENSION ||
     !geometry->output_h || geometry->output_h > TALKMAN_FACE_MAX_DIMENSION)
  count = 0;
 uint32_t previous = 0, central = 0, best = 0;
 uint32_t previous_distance = UINT32_MAX, central_distance = UINT32_MAX;
 int track = face->event_us && now >= face->event_us &&
             (retain_center || now - face->event_us <= TALKMAN_FACE_MAX_AGE_US);
 for (uint32_t i = 0; i < count; ++i) {
  const struct talkman_face_box *box = boxes + i;
  if (!box->w || box->x >= geometry->output_w ||
      box->w > geometry->output_w - box->x || !box->h ||
      box->y >= geometry->output_h || box->h > geometry->output_h - box->y)
   continue;
  weights[i] = box->w * box->h;
  int32_t x = box->x + box->w / 2, y = box->y + box->h / 2;
  int32_t dx = x - (int32_t)(geometry->output_w / 2);
  int32_t dy = y - (int32_t)(geometry->output_h / 2);
  uint32_t distance = dx * dx + dy * dy;
  if (distance < central_distance) {
   central = i;
   central_distance = distance;
  }
  dx = x - (int32_t)face->previous_x;
  dy = y - (int32_t)face->previous_y;
  distance = dx * dx + dy * dy;
  if (distance < previous_distance) {
   previous = i;
   previous_distance = distance;
  }
 }
 if (track)
  weights[previous] = weights[previous] * 3 / 2;
 weights[central] = weights[central] * 5 / 2;
 for (uint32_t i = 1; i < count; ++i) {
  if (weights[i] > weights[best])
   best = i;
 }
 if (!weights[best]) {
  *face = (struct talkman_front_face){0};
  return;
 }
 face->box = boxes[best];
 face->previous_x = face->box.x + face->box.w / 2;
 face->previous_y = face->box.y + face->box.h / 2;
 face->event_us = now;
}

static inline int talkman_face_grid_size(const struct talkman_awb_grid *grid,
 uint32_t *width, uint32_t *height)
{
 if (grid->h != 64 || grid->v != 48 || grid->region_w < 2 || grid->region_w > 128 ||
     grid->region_h < 2 || grid->region_h > 128 ||
     grid->offset_x > TALKMAN_FACE_MAX_DIMENSION || grid->offset_y > TALKMAN_FACE_MAX_DIMENSION)
  return 0;
 *width = grid->h * grid->region_w;
 *height = grid->v * grid->region_h;
 return 1;
}

/* The affine mapping follows the Clark face branch at 0x26b3e.
 * The BG origin and extent define the normalized coordinates sent to NIPS. */
static inline int talkman_front_face_edges(const struct talkman_front_face *face,
 const struct talkman_face_geometry *geometry, const struct talkman_awb_grid *grid,
 uint64_t now, uint16_t edges[4])
{
 uint32_t width, height;
 if (!face->event_us || now < face->event_us || now - face->event_us > TALKMAN_FACE_MAX_AGE_US ||
     !talkman_face_grid_size(grid, &width, &height))
  return 0;
 const struct talkman_face_box *vfe = &geometry->vfe, *box = &face->box;
 if (!geometry->output_w || !geometry->output_h ||
     !vfe->w || !vfe->h || vfe->x > TALKMAN_FACE_MAX_DIMENSION ||
     vfe->y > TALKMAN_FACE_MAX_DIMENSION || vfe->w > TALKMAN_FACE_MAX_DIMENSION ||
     vfe->h > TALKMAN_FACE_MAX_DIMENSION ||
     vfe->x > grid->offset_x + width || vfe->y > grid->offset_y + height ||
     vfe->x + vfe->w <= grid->offset_x || vfe->y + vfe->h <= grid->offset_y)
  return 0;
 uint32_t x = vfe->x + box->x * vfe->w / geometry->output_w;
 uint32_t y = vfe->y + box->y * vfe->h / geometry->output_h;
 uint32_t right = vfe->x + (box->x + box->w) * vfe->w / geometry->output_w;
 uint32_t bottom = vfe->y + (box->y + box->h) * vfe->h / geometry->output_h;
 uint32_t left = x > grid->offset_x ? x - grid->offset_x : 0;
 uint32_t top = y > grid->offset_y ? y - grid->offset_y : 0;
 if (right <= grid->offset_x || bottom <= grid->offset_y)
  return 0;
 right -= grid->offset_x;
 bottom -= grid->offset_y;
 if (right > width)
  right = width;
 if (bottom > height)
  bottom = height;
 if (right <= left || bottom <= top)
  return 0;
 edges[0] = left;
 edges[1] = top;
 edges[2] = right;
 edges[3] = bottom;
 return 1;
}

struct talkman_windows_face_roi {
 uint32_t vtable;
 float left, top, width, height;
 uint32_t type;
 float weight;
};
_Static_assert(sizeof(struct talkman_windows_face_roi) == 0x1c, "Windows TROI layout");

static inline int talkman_windows_face_from_edges(const struct talkman_awb_grid *grid,
 const uint16_t edges[4], struct talkman_windows_face_roi *roi)
{
 uint32_t width, height;
 if (!talkman_face_grid_size(grid, &width, &height) ||
     edges[0] >= edges[2] || edges[1] >= edges[3] || edges[2] > width || edges[3] > height)
  return 0;
 /* SaveFaceRoi divides both edges before subtracting. Default TROI weight is zero. */
 roi->left = (float)edges[0] / (float)width;
 roi->top = (float)edges[1] / (float)height;
 roi->width = (float)edges[2] / (float)width - roi->left;
 roi->height = (float)edges[3] / (float)height - roi->top;
 roi->type = 1;
 return 1;
}
static inline int talkman_windows_face_input(const struct talkman_aec_request *request,
 struct talkman_windows_face_roi *roi)
{
 uint16_t edges[4];
 memcpy(edges, request->reserved, sizeof(edges));
 return request->profile <= 1 && talkman_windows_face_from_edges(&request->statistics.grid, edges, roi);
}

static inline void talkman_awb_face_set(struct talkman_awb_request *q, const uint16_t edges[4])
{
 q->version=TALKMAN_AWB_FACE_VERSION;
 memcpy(&q->kelvin,edges,4);
 memcpy(&q->reserved,edges+2,4);
}

static inline int talkman_awb_face_input(const struct talkman_awb_request *q,
 struct talkman_windows_face_roi *roi)
{
 uint16_t edges[4];
 memcpy(edges,&q->kelvin,4);
 memcpy(edges+2,&q->reserved,4);
 return q->version==TALKMAN_AWB_FACE_VERSION && q->windows_mode==0 &&
        talkman_windows_face_from_edges(&q->grid,edges,roi);
}
#endif
