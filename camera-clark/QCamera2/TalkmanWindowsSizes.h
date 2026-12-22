/* Register-verified Windows IMX230 readouts, shared by both public APIs.
 * The legacy donor's fixed JPEG table omits 4992x3744 and truncates 3008 to
 * 3006. Do not change front-camera capabilities or unsupported sensor modes.
 */
#ifndef TALKMAN_WINDOWS_SIZES_H
#define TALKMAN_WINDOWS_SIZES_H
#include <cutils/properties.h>
#include "cam_intf.h"
#include "../sensors/imx230_long_exposure/native_ready.h"
#include "../sensors/imx230_long_exposure/winmodes_policy.h"

static inline int talkmanRe16NativeModesLevel(unsigned cameraId)
{
 if (cameraId != 0)
  return 0;
 char value[PROPERTY_VALUE_MAX] = {0};
 property_get(TALKMAN_RE16_NATIVE_MODES_PROP, value, "0");
 return talkman_re16_nativemodes_parse(value);
}

static inline bool talkmanNativeModes(unsigned cameraId)
{
 return cameraId == 0 && (talkmanRe16NativeModesLevel(cameraId) > 0 ||
     property_get_bool(TALKMAN_NATIVE_MODES_PROP, false));
}

/* The property alone is a request. The sensor library (another process)
 * proves that it installed the native tables by holding the lock checked
 * here (native_ready.h). */
static inline bool talkmanNativeModesReady(unsigned cameraId)
{
 return talkmanNativeModes(cameraId) &&
     talkman_native_ready_check(TALKMAN_NATIVE_READY_FILE);
}

/* Same predicate as the sensor-side picker for a still: the HAL treats a
 * JPEG as native exactly when the wrapper would choose DCC 2 or 3 (or DCC 1 /
 * 2x center-crop DCC 16/17 when re16.nativemodes is active). */
static inline bool talkmanNativeStillSize(unsigned width, unsigned height)
{
 return win_native_dcc(WIN_STREAM_SNAPSHOT, width, height, 0, 0) != 0;
}

static inline bool talkmanNativeStillSizeForLevel(unsigned width, unsigned height, int re16Level)
{
 if (re16Level <= 0)
  return talkmanNativeStillSize(width, height);
 return win_native_dcc_ext(WIN_STREAM_SNAPSHOT, width, height, 0, 0, re16Level) != 0;
}
/* Windows CPropertiesEA ctor 42e596..42e5a6: exposure compensation range
 * -18/6..+18/6 (+-3 EV) in 1/6 steps (GetExposureCompensationRange, vtable
 * slot18). The donor advertised +-2 EV. Both sensors; step unchanged. */
static inline void talkmanWindowsEvRange(cam_capability_t *cap)
{
 if(!cap||!property_get_bool("persist.camera.talkman.windowsev",1))return;
 if(cap->exp_compensation_step.numerator==1&&cap->exp_compensation_step.denominator==6&&
    cap->exposure_compensation_min==-12&&cap->exposure_compensation_max==12){
  cap->exposure_compensation_min=-18;cap->exposure_compensation_max=18;
 }
}
static inline void talkmanWindowsPictureSizes(unsigned cameraId,cam_capability_t *cap)
{
 talkmanWindowsEvRange(cap);
 if(cameraId||!cap||
    (!talkmanNativeModes(cameraId)&&
     (!property_get_bool("persist.camera.talkman.windowsgeometry",0)||
      !property_get_bool("persist.camera.talkman.fullraw",0)))||
    cap->pixel_array_size.width!=5344||cap->pixel_array_size.height!=3744||
    cap->picture_sizes_tbl_cnt>MAX_SIZES_CNT-2||!cap->picture_sizes_tbl_cnt||
    cap->supported_raw_dim_cnt>MAX_SIZES_CNT)return;
 bool readout=false;int64_t duration=0,stall=0;
 for(size_t i=0;i<cap->supported_raw_dim_cnt;++i)
  if(cap->raw_dim[i].width==5344&&cap->raw_dim[i].height==3744){readout=true;duration=cap->raw_min_duration[i];}
 if(!readout||duration<=0)return;
 struct Row {cam_dimension_t size;int64_t duration,jpegStall,stall;} rows[MAX_SIZES_CNT];
 size_t n=0;
 for(size_t i=0;i<cap->picture_sizes_tbl_cnt;++i){
  if(cap->picture_min_duration[i]>duration)duration=cap->picture_min_duration[i];
  if(cap->jpeg_stall_durations[i]>stall)stall=cap->jpeg_stall_durations[i];
  cam_dimension_t size=cap->picture_sizes_tbl[i];
  if(size.width==5344&&(size.height==3006||size.height==3008))continue;
  if(size.width==4992&&size.height==3744)continue;
  rows[n++]={size,cap->picture_min_duration[i],cap->jpeg_stall_durations[i],cap->stall_durations[i]};
 }
 rows[n++]={{4992,3744},duration,stall,stall};
 rows[n++]={{5344,3008},duration,stall,stall};
 for(size_t i=1;i<n;++i){Row row=rows[i];size_t j=i;
  while(j&&int64_t(rows[j-1].size.width)*rows[j-1].size.height<int64_t(row.size.width)*row.size.height){rows[j]=rows[j-1];--j;}rows[j]=row;
 }
 for(size_t i=0;i<n;++i){cap->picture_sizes_tbl[i]=rows[i].size;cap->picture_min_duration[i]=rows[i].duration;cap->jpeg_stall_durations[i]=rows[i].jpegStall;cap->stall_durations[i]=rows[i].stall;}
 cap->picture_sizes_tbl_cnt=n;
}
#endif
