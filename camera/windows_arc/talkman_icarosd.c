/* talkman-icarosd: supervisor for original Windows ARC still processing.
 * Runs as camera UID, accepts one authenticated request at a time from the
 * camera HAL (cameraserver) and runs the unmodified, separately verified
 * original-ARC executable in a fresh child process per photo. The child gets
 * the request memfds as /proc/self/fd/N paths. A fresh process per image keeps
 * the original PE/Win32 runtime state and guarded heap per photo (no history
 * growth), isolates faults and is bounded by a wall-clock timeout.
 * No camera, I2C or calibration writes; outputs only into the caller's memfd. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <poll.h>
#include <stddef.h>
#include <time.h>
#include <unistd.h>
#include <android/log.h>
#include <dlfcn.h>
#include <math.h>
#include "../sensors/imx230_long_exposure/clark_sensor_abi.h"
#include "talkman_arc_protocol.h"
#include "talkman_arc_fd.h"
#include "talkman_arc_worker_protocol.h"
#include "talkman_arc_win1to1.h"
#include "talkman_arc_face.h"
#include "talkman_arc_cover.h"
#include "talkman_hwjpeg_core.h"
#include "talkman_arc_hal_lsc.h"
#include "arc_raw_stats.h"
#include "arc_frame.h"
#include "talkman_3a_live.h"
#include "talkman_front_dng.h"
#include "../sensor_ack/sensor_temperature.h"
#include "../windows_aec/rear_still.h"
#include "../windows_aec/fnf_stats.h"
#include "../talkman_camsched.h"
#include <sys/system_properties.h>
#define LOG(...) __android_log_print(4,"TalkmanWindowsARC",__VA_ARGS__)
#define ARC_EXE "/vendor/bin/talkman-icaros-arc"
#define ICAROS_IMAGE "/vendor/etc/camera/windows-icaros-mapped.bin"
#define CRT_IMAGE "/vendor/etc/camera/windows-crt-mapped.bin"
#define TIMEOUT_MS 30000
#define ARC_GAIN_PROP "persist.vendor.camera.talkman.re16.arcgain"
#define ARC_LSC_PROP "persist.vendor.camera.talkman.re16.arclsc"
#define ARC_WIN_3A_PROP "persist.vendor.camera.talkman.re16.arcwin3a"
#define ARC_FRONT_COLOR_PROP "persist.vendor.camera.talkman.re16.frontcolor"
#define ARC_DIAG_PROP "persist.vendor.camera.talkman.re16.arcdiag"
#define ARC_DIRECT_PROP "persist.vendor.camera.talkman.re16.arcdirect"
#define ARC_WINFAST2_PROP "persist.vendor.camera.talkman.re16.winfast2"
#define ARC_APP_FAST_PROP "persist.vendor.camera.talkman.re16.stillfast"
#define ARC_VIDEO_START_PROP "persist.vendor.camera.talkman.re16.videostart"
#define ARC_RICH_ON_PROP "persist.vendor.camera.talkman.re16.richon"
#define ARC_HWJPEG_PROP TALKMAN_HWJPEG_PROP /* E8: hardware JPEG of the ARC render (v8) */
#include "talkman_arc_wait.h"
/* PROGRAM component gains for a packet that carries only the frame's Android
 * ISO (HAL path): the unchanged original sensor calculator splits the total
 * gain (ISO/50, base ISO 50) into the sensor analog and digital components it
 * programs, exactly as the mm-camera daemon does for that request. */
static const char *const SENSOR_LIB[2]={"/vendor/lib/libmmcamera_mot_imx230_clark.so","/vendor/lib/libmmcamera_ducati.so"};
static struct ducati_sensor_lib *sensor_lib[2];
static struct ducati_sensor_lib *rear_live_calculator;
static int prop_on(const char *name);

static struct ducati_sensor_lib *load_calculator(const char *path,
                                                struct ducati_sensor_lib **cached)
{
 if(*cached)return *cached;
 void *handle=dlopen(path,RTLD_NOW|RTLD_LOCAL);
 if(!handle)return NULL;
 struct ducati_sensor_lib *(*open_lib)(void)=dlsym(handle,"sensor_open_lib");
 if(open_lib)*cached=open_lib();
 if(!*cached)dlclose(handle);
 return *cached;
}
/* ISP digital gain (Q8) of the frames of the current request, in packet order; Windows passes it to ARC
 * as R.AEC.DigitalGainISPPreStats (harness, opt-in persist.camera.talkman.arc_inputs=1). */
static uint32_t isp_q8[3];static unsigned isp_n;
static int derive_gains(int fd,uint32_t camera,uint32_t *hd,int llf,int live_gain){
 uint32_t extra=256;
 if(llf){
  if(hd[12]||hd[13]<256||hd[13]>2048)return 7;
  extra=hd[13];hd[13]=0;
 }
 if(hd[12]||hd[13]){if(isp_n<3)isp_q8[isp_n++]=256;return 0;} /* caller-supplied gains: no ISP part known */
 uint32_t iso=TALKMAN_ARC_W8_ISO(hd[8]); /* bits 16..31: EV marker/value (R09), 12..15 AwbMode (R10) for the harness */
 if(!iso||iso<50||iso>51200||(llf&&iso>402))return 1;
 struct ducati_sensor_lib *lib=NULL;
 if(live_gain&&camera==0)
  lib=load_calculator("/vendor/lib/libmmcamera_mot_imx230_longexp.so",&rear_live_calculator);
 const int used_live=lib!=NULL;
 if(!lib)lib=load_calculator(SENSOR_LIB[camera],&sensor_lib[camera]);
 if(!lib)return 2;
 struct ducati_exposure e={0};
 float gain=(float)iso/50.0f;
 if(!lib->exposure.calculate||lib->exposure.calculate(gain,1000,&e))return 4;
 if(live_gain)
  LOG("RE16_ARC_GAIN camera=%u etUs=%u iso=%u calculator=%s",
      camera,hd[7],iso,used_live?"imx230-wrapper":"legacy-fallback");
 uint32_t a=(uint32_t)lroundf(e.sensor_real_gain*256.0f),d=(uint32_t)lroundf(e.sensor_real_digital_gain*256.0f);
 if(a<256||d<256)return 5;
 uint32_t q[2]={a,d};if(pwrite(fd,q,8,12*4)!=8)return 6;
 hd[12]=a;hd[13]=d;
 if(isp_n<3){uint32_t v=(uint32_t)lroundf(e.digital_gain*extra);isp_q8[isp_n++]=v<256?256:v;}
 if(llf){
  /* Only the ARC header carries the post-RAW gain. Clark programmed the
   * reported ISO; the retained analogue/digital metadata describes that RAW. */
  uint32_t target=(iso*extra+128)/256;
  uint32_t mask=TALKMAN_ARC_W8_AWB(hd[8])>=0?0xfffu:0xffffu;
  uint32_t word=(hd[8]&~mask)|target;
  if(target>mask||pwrite(fd,&word,sizeof word,8*4)!=sizeof word)return 8;
  LOG("LLF_GAIN camera=%u rawIso=%u arcIso=%u analogQ8=%u sensorQ8=%u ispQ8=%u",
      camera,iso,target,a,d,isp_q8[isp_n-1]);
 }
 LOG("ARC_GAIN_DERIVED camera=%u iso=%u request=%.4f analog_q8=%u digital_q8=%u isp_digital=%.4f",camera,iso,(double)gain,a,d,(double)e.digital_gain);
 return 0;
}
static int frame_active;
static int arc_bind_frame(int fd,unsigned camera,uint32_t *hd);
static int arc_bind_frame_v2(int fd,unsigned camera,uint32_t *hd);
static int derive_gains_win1to1(int fd,uint32_t camera,uint32_t *hd);
static void arc_update_win_iso_word(int fd,uint32_t camera,uint32_t *hd,uint32_t isp);
static int check_packet(int fd,uint32_t camera,uint32_t bytes,uint32_t *w,uint32_t *h,int llf,int live_gain,int want_frame,int win1to1){
 struct stat st;uint32_t hd[14];
 if(fstat(fd,&st)||st.st_size<(off_t)bytes||bytes<TALKMAN_ARC_PACKET_HEADER||bytes>64u*1024*1024)return 1;
 if(pread(fd,hd,sizeof(hd),0)!=(ssize_t)sizeof(hd))return 2;
 if(hd[0]!=TALKMAN_ARC_PACKET_MAGIC||hd[1]!=2||hd[9]+TALKMAN_ARC_PACKET_HEADER!=bytes||(uint64_t)hd[4]*hd[3]!=hd[9])return 3;
 /* Only the two real sensor geometries with their owner calibrations. */
 /* rear also 5344x3008: the 16:9 still window rows 368..3376, the exact input of Windows ARC (R17) */
 if(camera==0?(hd[2]!=5344||(hd[3]!=3744&&hd[3]!=3008)):camera==1?(hd[2]!=2592||hd[3]!=1944):1)return 4;
 if(win1to1&&want_frame){
  frame_active=arc_bind_frame_v2(fd,camera,hd);
  if(frame_active<0)return 6;
 }
 if(!frame_active&&want_frame){
  frame_active=arc_bind_frame(fd,camera,hd);
  if(frame_active<0)return 6;
 }
 if(!frame_active){
  if(win1to1&&!llf){
   if(derive_gains_win1to1(fd,camera,hd))return 6;
  }else if(derive_gains(fd,camera,hd,llf,live_gain))return 6;
 }
 if(hd[12]<256||hd[13]<256||!hd[7])return 5;
 if(win1to1&&!llf&&isp_n>0)
  arc_update_win_iso_word(fd,camera,hd,isp_q8[isp_n-1]);
 *w=hd[2];*h=hd[3];return 0;
}
static int prop_on(const char *name){char v[PROP_VALUE_MAX]={0};__system_property_get(name,v);return !strcmp(v,"1");}
static int raw_lsc_active; /* per connection child */
/* B01: face box of the render being served (matched v11 hint), per connection child. */
static int arc_face_active;
static float arc_face_box[4];
static int arc_win_3a_enabled(uint32_t camera)
{
 return camera < 2 && prop_on(camera ? ARC_FRONT_COLOR_PROP : ARC_WIN_3A_PROP);
}
static uint64_t now_us(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;return (uint64_t)t.tv_sec*1000000u+t.tv_nsec/1000u;}
/* Latest really forwarded original AWB result + gamma curve for this camera
 * (written by the original-AWB bridge). 0 on success. */
static int read_3a(uint32_t camera,struct talkman_3a_live *out){
 int rc=talkman_3a_snapshot(camera,out);
 if(rc)return rc;
 if(out->magic!=TALKMAN_3A_LIVE_MAGIC||out->version!=1||out->profile!=camera||out->compact[112]>1)return 4;
 uint64_t n=now_us();if(n<out->time_us||n-out->time_us>5000000u)return 5;
 return 0;
}
static int mfd_with(const char *name,const void *data,size_t size){
 int fd=memfd_create(name,MFD_CLOEXEC);if(fd<0)return -1;
 if(write(fd,data,size)!=(ssize_t)size){close(fd);return -1;}return fd;
}
static void dump(const char *path,int fd,size_t size){
 int o=open(path,O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC,0640);if(o<0)return;
 char buf[65536];size_t done=0;while(done<size){ssize_t n=pread(fd,buf,sizeof(buf)<size-done?sizeof(buf):size-done,done);if(n<=0)break;if(write(o,buf,n)!=n)break;done+=n;}
 close(o);
}
#define ANALYZER_EXE "/vendor/bin/talkman-icaros-analyzer"
#define DIRECT_ANALYZER_EXE "/vendor/bin/talkman-icaros-direct-analyzer"
#define WORK_DIR "/data/vendor/camera/arc-work"
/* Windows single-still path: original Write_Task(count1) selects the
 * "Analyzer" pipe (RawDecode, Pedestal/Defect, Gather3AStats, Run3AAndLSCA,
 * own AWB/CCM/gamma) with the factory FE9D settings of the matching DCC.
 * The "Default" pipe has no WB/CCM stage (green raw colour). */
static int use_analyzer(void){char v[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.arcpipe",v);return strcmp(v,"default")!=0;}
static enum arcfast_mode fast_mode(void)
{
 char value[PROP_VALUE_MAX]={0};
 __system_property_get("persist.camera.talkman.arcfast",value);
 return arcfast_mode(value);
}
/* NOT 1:1 with Windows. A rear renderer can signal exit instead of
 * polling every 20 ms. arc_wait retains the original deadline/fallback. */
static enum arcfast_mode render_wait(uint32_t camera,enum arcfast_mode mode)
{
 return !camera&&mode==ARCFAST_OFF&&prop_on(ARC_WINFAST2_PROP)?ARCFAST_ON:mode;
}
static unsigned long long cpu_us(struct timeval value)
{
 return (unsigned long long)value.tv_sec*1000000u+value.tv_usec;
}
static void log_worker(const char *exe,const char *render,pid_t pid,enum arcfast_mode mode,
                       const struct arc_wait_stats *stats,uint32_t elapsed,uint64_t copy,int rc)
{
 if(mode==ARCFAST_OFF)return;
 LOG("ARC_STAGE worker=%ld exe=%s render=%s wait=%s wait_errno=%d worker_ms=%u user_us=%llu sys_us=%llu copy_us=%llu status=%d",
     (long)pid,exe,render,mode==ARCFAST_TRACE?"poll":stats->fast_error?"poll-fallback":"event",
     stats->fast_error,elapsed,cpu_us(stats->usage.ru_utime),cpu_us(stats->usage.ru_stime),
     (unsigned long long)copy,rc);
}
/* expect 0 = any size up to 128 MiB (DNG, R19); the size copied is left in copied_bytes */
static size_t copied_bytes;
static int copy_out(const char *path,int output,size_t expect,size_t offset){
 int in=open(path,O_RDONLY|O_CLOEXEC);if(in<0)return 1;
 struct stat st;if(fstat(in,&st)){close(in);return 2;}
 if(!expect){if(st.st_size<=0||st.st_size>(off_t)(128u<<20)){close(in);return 2;}expect=(size_t)st.st_size;}
 else if((size_t)st.st_size!=expect){close(in);return 2;}
 copied_bytes=expect;
 char buf[65536];size_t done=0;int rc=0;
 while(done<expect){ssize_t n=read(in,buf,sizeof(buf));if(n<=0){rc=3;break;}if(pwrite(output,buf,n,offset+done)!=n){rc=4;break;}done+=n;}
 close(in);return rc;
}
#define HDR_EXE "/vendor/bin/talkman-icaros-hdr"
#define HDR_TEMP_EXE "/vendor/bin/talkman-icaros-temp-hdr"
#include "talkman_arc_hdr_temperature.h"
/* The handler serves a single request at a time. Children see this mapping
 * only during Natural + Artistic. Parent reads it after reaping each child. */
static struct arc_hdr_temperature *hdr_temperature;
/* R19: original Windows ARC DNG encoder (Analyzer_Gpu pipe + 004_DngEncoder), protocol v5 */
#define DNG_EXE "/vendor/bin/talkman-icaros-dng"
#define FNF_EXE "/vendor/bin/talkman-icaros-fnf"
#define LLF_EXE "/vendor/bin/talkman-icaros-llf"
/* Original Windows ARC pipes run in a fresh process: count1 Analyzer (single
 * still), count3 MultiFrame_HDR (mode3: reference, darker, lighter) and count2
 * MultiFrame_FnF (mode2: reference without flash, flash frame index1). */
/* hdr_config: NULL = harness default (Natural); "Artistic" = second rendering of the same bracket (R14,
 * Windows .nar ArtisticHDR from Arc.HDR_ArcSoft.Config[Artistic]); written at out_offset of the output. */
/* zoom: NULL, or "factor,width,height" = Windows zoom through the original ARC scaler (R17); the harness
 * then writes the LowRes output as lowres.bin and w,h are the target size. */
static const char *temperature_status(enum talkman_temp_status status)
{
 static const char *const names[]={
  "ok","raw-clock","raw-too-old","record-open","record-invalid","producer-unlocked",
  "no-matching-stream","no-near-sample",
 };
 return names[status];
}

static int set_sensor_temperature(const int *packets,unsigned count,int per_frame)
{
 if(!per_frame)count=1; /* Legacy LLF/DNG workers accept one scalar. */
 struct talkman_temp_record record;
 struct talkman_temp_sample samples[TALKMAN_TEMP_MAX_FRAMES];
 enum talkman_temp_status statuses[TALKMAN_TEMP_MAX_FRAMES];
 uint64_t raw_us[TALKMAN_TEMP_MAX_FRAMES]={0};
 for(unsigned i=0;i<count;i++){
  uint64_t ns=0;
  if(pread(packets[i],&ns,sizeof(ns),40)==sizeof(ns))
   raw_us[i]=ns/1000u;
 }

 uint64_t entered=now_us(),now;
 int ipc_error;
 for(;;){
  enum talkman_temp_status ipc=talkman_temp_snapshot(&record);
  ipc_error=ipc==TEMP_OPEN?errno:0;
  now=now_us();
  int pending=0;
  for(unsigned i=0;i<count;i++){
   uint64_t raw=raw_us[i];
   statuses[i]=ipc==TEMP_OK?talkman_temp_select(&record,now,raw,&samples[i]):ipc;
   int may_arrive=statuses[i]==TEMP_NO_NEAR_SAMPLE||statuses[i]==TEMP_NO_STREAM||
                  (statuses[i]==TEMP_OPEN&&ipc_error==ENOENT);
   if(may_arrive&&raw&&raw<=now&&now-raw<TALKMAN_TEMP_MAX_AFTER_US)
    pending=1;
  }
  /* A fast first still can arrive before the first periodic read. Let the
   * worker use its normal slot and keep the delay bounded on failure. */
  if(!per_frame||!pending||!entered||now<entered||now-entered>=1000000u)
   break;
  usleep(25000);
 }

 int values[TALKMAN_TEMP_MAX_FRAMES]={-128,-128,-128};
 unsigned matched=0;
 for(unsigned i=0;i<count;i++){
  uint64_t raw=raw_us[i];
  if(!raw){
   LOG("ARC_SENSOR_TEMP source=T20 frame=%u reason=missing-raw-timestamp",i);
   continue;
  }
  enum talkman_temp_status status=statuses[i];
  if(status!=TEMP_OK){
   LOG("ARC_SENSOR_TEMP source=T20 frame=%u reason=%s errno=%d raw_us=%llu now_us=%llu wait_us=%llu",
       i,temperature_status(status),ipc_error,(unsigned long long)raw,(unsigned long long)now,
       (unsigned long long)(now>=entered?now-entered:0));
   continue;
  }
  struct talkman_temp_sample sample=samples[i];
  values[i]=sample.celsius;
  ++matched;
  int64_t delta=(int64_t)raw-(int64_t)sample.time_us;
  LOG("ARC_SENSOR_TEMP source=imx230 frame=%u c=%d generation=%u sample_us=%llu raw_us=%llu now_us=%llu raw_minus_sample_us=%lld wait_us=%llu",
      i,sample.celsius,sample.generation,(unsigned long long)sample.time_us,
      (unsigned long long)raw,(unsigned long long)now,(long long)delta,
      (unsigned long long)(now>=entered?now-entered:0));
 }
 if(!matched)
  return 0;
 char value[24];
 if(per_frame){
  snprintf(value,sizeof(value),"%d,%d,%d",values[0],values[1],values[2]);
  if(!setenv("TALKMAN_SENSOR_TEMP_FRAMES",value,1))
   return 1;
 }else if(values[0]!=-128){
  snprintf(value,sizeof(value),"%d",values[0]);
  if(!setenv("TALKMAN_SENSOR_TEMP",value,1))
   return 1;
 }else return 0;
 LOG("ARC_SENSOR_TEMP source=T20 reason=env-error errno=%d",errno);
 return 0;
}

static const char *temperature_worker(const char *exe)
{
 if(!strcmp(exe,ANALYZER_EXE))return "/vendor/bin/talkman-icaros-temp-analyzer";
 if(!strcmp(exe,HDR_EXE))return "/vendor/bin/talkman-icaros-temp-hdr";
 if(!strcmp(exe,FNF_EXE))return "/vendor/bin/talkman-icaros-temp-fnf";
 return NULL;
}
static int run_pipe_z(const char *exe,uint32_t camera,const int *packets,unsigned count,int output,uint32_t w,uint32_t h,uint32_t *elapsed,const char *hdr_config,size_t out_offset,const char *zoom,int lsc_fd,uint64_t deadline);
static int run_pipe(const char *exe,uint32_t camera,const int *packets,unsigned count,int output,uint32_t w,uint32_t h,uint32_t *elapsed,const char *hdr_config,size_t out_offset){
 return run_pipe_z(exe,camera,packets,count,output,w,h,elapsed,hdr_config,out_offset,NULL,-1,0);
}
/* B03 (re16.fnfstats): hand the measured OPS.AEC values to the flash/no-flash worker, only as a
 * complete set that matches both raw frames. Anything else leaves Icaros at its -1 defaults. */
static void fnf_stats_env(const char *exe,uint32_t camera,const int *packets,unsigned count){
 unsetenv(TALKMAN_FNF_ENV);
 if(camera!=0||count!=2||strcmp(exe,FNF_EXE)||!prop_on(TALKMAN_FNF_PROP))return;
 struct talkman_fnf_file record;
 uint64_t ns[2]={0,0};
 for(unsigned i=0;i<2;++i)if(pread(packets[i],&ns[i],sizeof(ns[i]),40)!=sizeof(ns[i]))ns[i]=0;
 if(!talkman_fnf_read(TALKMAN_FNF_PATH_REAR,0,&record)){LOG("RE16_ARC_FNF_STATS unavailable reason=record");return;}
 const uint64_t now=now_us(),ref=ns[0]/1000u,flash=ns[1]/1000u;
 if(!talkman_fnf_matches(&record,now,ref,flash)){
  LOG("RE16_ARC_FNF_STATS unavailable reason=time nf_us=%llu f_us=%llu ref_us=%llu flash_us=%llu now_us=%llu",
      (unsigned long long)record.nf_us,(unsigned long long)record.f_us,(unsigned long long)ref,
      (unsigned long long)flash,(unsigned long long)now);
  return;
 }
 char value[96];
 if(!talkman_fnf_format(record.v,value,sizeof(value))||setenv(TALKMAN_FNF_ENV,value,1))return;
 LOG("RE16_ARC_FNF_STATS values=%s seq=%u model_fuse=%d",value,record.seq_head,
     talkman_fnf_model(record.v,1.f,1.f,1.f));
}
static int run_pipe_z(const char *exe,uint32_t camera,const int *packets,unsigned count,int output,uint32_t w,uint32_t h,uint32_t *elapsed,const char *hdr_config,size_t out_offset,const char *zoom,int lsc_fd,uint64_t deadline){
 const int hdr_pair=hdr_config&&!strcmp(hdr_config,"Both");
 char in[3][40]={{0}};
 for(unsigned i=0;i<count;i++)snprintf(in[i],sizeof(in[i]),"/proc/self/fd/%d",packets[i]);
 const char *dcc=camera?"/vendor/etc/camera/windows-front.dcc":"/vendor/etc/camera/windows-rear.dcc";
 const char *nvm=camera?"/data/vendor/camera/windows-owner-front-parsed-nvm.bin":"/data/vendor/camera/windows-owner-parsed-nvm.bin";
 const char *factory=camera?"/vendor/etc/camera/windows-factory-front.bin":"/vendor/etc/camera/windows-factory-rear.bin";
 static unsigned serial;char dir[96],outfile[160],meta[160];
 snprintf(dir,sizeof(dir),WORK_DIR "/%d-%u",getpid(),++serial);
 if(zoom){snprintf(outfile,sizeof(outfile),"%s/lowres.bin",dir);snprintf(meta,sizeof(meta),"%s/lowres-metadata.kurre",dir);}
 else{snprintf(outfile,sizeof(outfile),"%s/frame%u-output0.bin",dir,count-1);snprintf(meta,sizeof(meta),"%s/frame%u-output0-metadata.kurre",dir,count-1);}
 const int keep_metadata=count==1&&!strcmp(exe,ANALYZER_EXE)&&prop_on(ARC_DIAG_PROP);
 if(count==1&&prop_on("persist.camera.talkman.arcdump")){struct stat st;if(!fstat(packets[0],&st))dump(camera?"/data/vendor/camera/arc-dump-front.packet":"/data/vendor/camera/arc-dump-rear.packet",packets[0],(size_t)st.st_size);}
 mkdir(WORK_DIR,0750);if(mkdir(dir,0750))return 30;
 const int win_3a=!zoom&&count==1&&!strcmp(exe,ANALYZER_EXE)&&(frame_active||raw_lsc_active||prop_on(ARC_WIN1TO1_PROP)||arc_win_3a_enabled(camera));
 const int has_trial_worker=!zoom&&count==1&&!strcmp(exe,ANALYZER_EXE)&&
                  (keep_metadata||lsc_fd>=0||win_3a||arc_face_active||prop_on(ARC_DIRECT_PROP))&&!access(DIRECT_ANALYZER_EXE,X_OK);
 if(camera==1&&win_3a)
  LOG("RE16_FRONT_COLOR camera=1 analyzer=%s",has_trial_worker?"windows-3a":"worker-unavailable");
 /* NOT 1:1 with Windows. Keep the chosen renderer, omit its file round trip. */
 const int direct=has_trial_worker&&(prop_on(ARC_DIRECT_PROP)||(!camera&&prop_on(ARC_WINFAST2_PROP)));
 const int use_lsc=has_trial_worker&&lsc_fd>=0;
 if(use_lsc&&keep_metadata&&prop_on("persist.camera.talkman.arcdump"))
  dump(camera?"/data/vendor/camera/arc-dump-front-lsc.f32":
              "/data/vendor/camera/arc-dump-rear-lsc.f32",lsc_fd,
       TALKMAN_ARC_LSC_FLOATS*sizeof(float));
 /* The caller can pre-size the memfd. Clear it for the direct path so an
  * old worker ignoring the fd cannot make an empty render look valid. */
 if(direct&&ftruncate(output,0)){rmdir(dir);return 19;}
 /* Windows writes the face on every still frame (MFT CreateStillMetadata 0x1001f6e8). Only
  * Analyzer (zoom too), HDR and FnF get it here. A renderer built before B01 ignores the
  * variable, so this reports what was sent, not what was applied. */
 const int send_face=arc_face_active&&(!strcmp(exe,ANALYZER_EXE)||!strcmp(exe,HDR_EXE)||!strcmp(exe,FNF_EXE));
 if(send_face)LOG("RE16_ARC_FACE camera=%u sent=1 via=env frames=%u",camera,count);
 enum arcfast_mode fast=fast_mode();
 uint64_t origin=keep_metadata?now_us():0;
 uint64_t start=now_ms();
 const uint32_t limit=deadline?arc_remaining_ms(deadline,start,TIMEOUT_MS):(count>1?240000u:TIMEOUT_MS);
 if(!limit){rmdir(dir);return 22;}
 pid_t pid=fork();
 if(pid<0){rmdir(dir);return 20;}
 if(!pid){
  for(unsigned i=0;i<count;i++)fcntl(packets[i],F_SETFD,0);
  int null=open("/dev/null",O_RDWR);if(null>=0){dup2(null,0);dup2(null,1);dup2(null,2);}
  if(hdr_config)setenv("TALKMAN_HDR_CONFIG",hdr_config,1);
  unsetenv(TALKMAN_ARC_FACE_ENV);
  if(send_face){
   char face[64];
   if(!talkman_arc_face_format(arc_face_box,face,sizeof face)||setenv(TALKMAN_ARC_FACE_ENV,face,1))
    unsetenv(TALKMAN_ARC_FACE_ENV);
  }
  fnf_stats_env(exe,camera,packets,count);
  if(zoom)setenv("TALKMAN_ARC_ZOOM",zoom,1);
  int dng=!strcmp(exe,DNG_EXE);
  if(dng){
   unsetenv(TALKMAN_DNG_MAP_FD);
   if(lsc_fd>=0&&!fcntl(lsc_fd,F_SETFD,0)){
    char fd[16];snprintf(fd,sizeof(fd),"%d",lsc_fd);
    setenv(TALKMAN_DNG_MAP_FD,fd,1);
   }
  }
  if(dng){setenv("TALKMAN_DNG_MAKE","Microsoft",1);setenv("TALKMAN_DNG_MODEL","Lumia 950",1);}
  uint64_t input_start=fast!=ARCFAST_OFF?now_us():0;
  int add_inputs=dng||!strcmp(exe,LLF_EXE)||prop_on("persist.camera.talkman.arc_inputs")||
                 (camera==0&&!strcmp(exe,ANALYZER_EXE)&&prop_on(ARC_GAIN_PROP));
  if(win_3a&&has_trial_worker&&setenv("TALKMAN_ARC_WIN_3A","1",1))_exit(137);
  if(add_inputs||(win_3a&&has_trial_worker)){ /* the DNG encoder also needs these frame inputs */
   char l[48];snprintf(l,sizeof l,"%u,%u,%u",isp_q8[0]?isp_q8[0]:256,isp_q8[1]?isp_q8[1]:256,isp_q8[2]?isp_q8[2]:256);
   setenv("TALKMAN_ARC_INPUTS","1",1);setenv("TALKMAN_ISP_DG_Q8",l,1);
  }
  struct arc_hdr_temperature *snapshot=!strcmp(exe,HDR_EXE)?hdr_temperature:NULL;
  int reuse_temperature=snapshot&&snapshot->ready;
  if(reuse_temperature){
   if(arc_hdr_temperature_restore(snapshot))_exit(134);
   if(snapshot->worker)exe=HDR_TEMP_EXE;
  }else{
   unsetenv("TALKMAN_SENSOR_TEMP");
   unsetenv("TALKMAN_SENSOR_TEMP_FRAMES");
   if(camera==0&&prop_on(TALKMAN_TEMP_PROP)){
    const char *worker=temperature_worker(exe);
    if(worker){
     if(access(worker,X_OK))LOG("ARC_SENSOR_TEMP source=T20 reason=worker-unavailable errno=%d",errno);
     else if(set_sensor_temperature(packets,count,1))exe=worker;
    }else if(add_inputs)set_sensor_temperature(packets,count,0);
   }else if(add_inputs&&camera==0){
    /* Preserve the legacy R02 kernel input when the userspace trial is off. */
    int tf=open("/sys/module/msm_sensor/parameters/talkman_sensor_temperature",O_RDONLY|O_CLOEXEC);
    if(tf>=0){char t[16]={0};ssize_t k=read(tf,t,sizeof t-1);close(tf);int tv=k>0?atoi(t):-128;
     if(tv>-128&&tv<=127){char tb[8];snprintf(tb,sizeof tb,"%d",tv);setenv("TALKMAN_SENSOR_TEMP",tb,1);}}
   }
  }
  if(fast!=ARCFAST_OFF)
   LOG("ARC_STAGE worker=%ld exe=%s render=%s child_inputs_us=%llu",
       (long)getpid(),exe,hdr_config?hdr_config:"default",
       (unsigned long long)(now_us()-input_start));
  if(snapshot){
   if(!reuse_temperature&&arc_hdr_temperature_save(snapshot,!strcmp(exe,HDR_TEMP_EXE)))
    LOG("ARC_HDR_TEMP_FALLBACK worker=%ld reason=temperature-env-size",(long)getpid());
   if(snapshot->ready)
    LOG("ARC_STAGE worker=%ld hdr_temperature=%s",(long)getpid(),
        reuse_temperature?"reused":"selected");
  }
  if(has_trial_worker)exe=DIRECT_ANALYZER_EXE;
  if(origin&&has_trial_worker){
   char stamp[24];snprintf(stamp,sizeof stamp,"%llu",(unsigned long long)origin);
   if(setenv("TALKMAN_ARC_START_US",stamp,1))LOG("RE16_ARC_TIME env_error=%d",errno);
  }
  if(use_lsc){
   if(fcntl(lsc_fd,F_SETFD,0))_exit(135);
   char fd[16];snprintf(fd,sizeof(fd),"%d",lsc_fd);
   if(setenv("TALKMAN_ARC_LSC_FD",fd,1))_exit(135);
  }
  if(direct){
   if(fcntl(output,F_SETFD,0))_exit(135);
   char fd[16];snprintf(fd,sizeof(fd),"%d",output);
   if(setenv("TALKMAN_ARC_OUTPUT_FD",fd,1))_exit(135);
  }
  if(count==1)execl(exe,exe,ICAROS_IMAGE,CRT_IMAGE,dcc,nvm,dir,factory,in[0],(char *)NULL);
  else if(count==2)execl(exe,exe,ICAROS_IMAGE,CRT_IMAGE,dcc,nvm,dir,factory,in[0],in[1],(char *)NULL);
  else {
   const char *selected=hdr_pair?"/vendor/bin/talkman-icaros-hdr-pair":exe;
   execl(selected,selected,ICAROS_IMAGE,CRT_IMAGE,dcc,nvm,dir,factory,in[0],in[1],in[2],(char *)NULL);
  }
  _exit(127);
 }
 int status=0;
 struct arc_wait_stats stats={0};
 int rc=arc_wait(pid,start,limit,&status,!strcmp(exe,DNG_EXE)?fast:render_wait(camera,fast),&stats);
 *elapsed=(uint32_t)(now_ms()-start);
 if(!rc)rc=!WIFEXITED(status)?23:(WEXITSTATUS(status)?100+WEXITSTATUS(status):0);
 uint64_t copy_start=(keep_metadata||fast!=ARCFAST_OFF)?now_us():0;
 if(hdr_pair){
  size_t one=(size_t)w*h*3/2;
  for(unsigned i=0;i<2;i++){
   snprintf(outfile,sizeof(outfile),"%s/hdr-%s.nv12",dir,i?"artistic":"natural");
   if(!rc&&copy_out(outfile,output,one,i*one))rc=25;
   unlink(outfile);
  }
  LOG("ARC_HDR_PAIR_WORKER pid=%ld status=%d elapsed_ms=%u",(long)pid,rc,*elapsed);
 }else if(!direct&&!rc&&copy_out(outfile,output,(size_t)w*h*3/2,out_offset)){
  rc=25;
 }
 if(direct){
  const size_t bytes=(size_t)w*h*3/2;
  struct stat result;
  const char *transport="memfd";
  if(!rc&&(fstat(output,&result)||result.st_size!=(off_t)bytes)){
   /* A worker can render the same output through its original file path. */
   transport="file";
   if(copy_out(outfile,output,bytes,0))rc=25;
  }
  LOG("RE16_ARC_DIRECT worker=%ld bytes=%zu status=%d elapsed_ms=%u transport=%s",
      (long)pid,bytes,rc,*elapsed,transport);
 }
 if(keep_metadata)LOG("RE16_ARC_TIME worker=%ld camera=%u worker_ms=%u copy_us=%llu direct=%d instrumented=%d status=%d",
     (long)pid,camera,*elapsed,(unsigned long long)(now_us()-copy_start),direct,has_trial_worker,rc);
 log_worker(has_trial_worker?DIRECT_ANALYZER_EXE:exe,hdr_config?hdr_config:"default",pid,fast,&stats,*elapsed,
            copy_start?now_us()-copy_start:0,rc);
 if(!rc&&camera==1&&use_lsc&&win_3a&&prop_on(FRONT_DNG_PROP)&&
    prop_on("persist.vendor.camera.talkman.re16.dngwin")){
  uint64_t ts=0;
  int ok=pread(packets[0],&ts,sizeof ts,40)==sizeof ts&&front_lsc_publish(meta,ts);
  LOG("RE16_DNG_LSC camera=1 raw_ns=%llu saved=%d",(unsigned long long)ts,ok);
 }
 if(keep_metadata&&!rc){
  const char *path=camera?"/data/vendor/camera/arc-dump-front-metadata.kurre":
                          "/data/vendor/camera/arc-dump-rear-metadata.kurre";
  const int result=rename(meta,path);
  const int error=result?errno:0;
  uint64_t raw_ns=0;
  if(pread(packets[0],&raw_ns,sizeof(raw_ns),40)!=sizeof(raw_ns))raw_ns=0;
  LOG("RE16_ARC_META camera=%u status=%d errno=%d raw_ns=%llu path=%s",
      camera,result,error,(unsigned long long)raw_ns,path);
 }
 unlink(outfile);unlink(meta);
 if(!strcmp(exe,LLF_EXE)){
  /* On error or a multi-output run the child can leave earlier descriptors. */
  for(unsigned frame=0;frame<count;frame++) for(unsigned index=0;index<20;index++){
   snprintf(outfile,sizeof(outfile),"%s/frame%u-output%u.bin",dir,frame,index);
   snprintf(meta,sizeof(meta),"%s/frame%u-output%u-metadata.kurre",dir,frame,index);
   unlink(outfile);unlink(meta);
  }
  LOG("LLF_PIPE_RESULT processStatus=%d rc=%d elapsed_ms=%u",status,rc,*elapsed);
 }
 if(zoom){char o2[160];for(unsigned i=0;i<4;i++){snprintf(o2,sizeof o2,"%s/frame0-output%u.bin",dir,i);unlink(o2);snprintf(o2,sizeof o2,"%s/frame0-output%u-metadata.kurre",dir,i);unlink(o2);}}
 rmdir(dir);
 return rc;
}
static int run_analyzer(uint32_t camera,int packet,int output,uint32_t w,uint32_t h,uint32_t *elapsed,int lsc_fd,uint64_t deadline){
 return run_pipe_z(ANALYZER_EXE,camera,&packet,1,output,w,h,elapsed,NULL,0,NULL,lsc_fd,deadline);
}
static int cover_mode(void){
 char v[PROP_VALUE_MAX]={0};__system_property_get(TALKMAN_ARC_COVER_PROP,v);return talkman_cover_mode(v);
}
/* re16.cover: after a successful HDR or FnF render, turn the first NV12 image of the output into
 * the Windows cover. The reference is an Analyzer render of packets[0], run after the multi-frame
 * worker has exited (not the pipeline's own Reference node: not 1:1). Any failure leaves the
 * output as it was. */
static void cover_apply(uint32_t camera,uint32_t mode,const int *packets,unsigned count,int output,
                        uint32_t w,uint32_t h,uint32_t *elapsed,uint64_t deadline,uint32_t seq){
 const int m=cover_mode();
 struct talkman_cover c;
 if(!m||!use_analyzer())return;
 if(mode==2&&count==2)c=talkman_cover_fnf(m==2);
 else if(mode==3&&count==3){
  if(m!=2){ /* the HDRCover thresholds need OPS.AEC.NF statistics, not measured for HDR yet */
   LOG("RE16_ARC_COVER seq=%u camera=%u mode=hdr skipped=no-statistics",seq,camera);return;
  }
  c=talkman_cover_hdr(0,0,0.f,0.f,0,0.f,1);
 }else return;
 if(!c.reference)return;
 const size_t bytes=(size_t)w*h*3/2;
 uint32_t ms=0;int rc=-1,applied=0;
 int ref=memfd_create("arc-cover",MFD_CLOEXEC);
 if(ref>=0&&!ftruncate(ref,(off_t)bytes))rc=run_analyzer(camera,packets[0],ref,w,h,&ms,-1,deadline);
 *elapsed+=ms;
 struct stat rs,os;
 if(!rc&&!fstat(ref,&rs)&&rs.st_size==(off_t)bytes&&!fstat(output,&os)&&os.st_size>=(off_t)bytes){
  uint8_t *src=mmap(NULL,bytes,PROT_READ,MAP_SHARED,ref,0);
  uint8_t *dst=mmap(NULL,bytes,PROT_READ|PROT_WRITE,MAP_SHARED,output,0);
  if(src!=MAP_FAILED&&dst!=MAP_FAILED){
   if(c.rendered)talkman_cover_blend(dst,src,bytes,c);else memcpy(dst,src,bytes);
   applied=1;
  }
  if(src!=MAP_FAILED)munmap(src,bytes);
  if(dst!=MAP_FAILED)munmap(dst,bytes);
 }
 if(ref>=0)close(ref);
 LOG("RE16_ARC_COVER seq=%u camera=%u mode=%s reference=%u rendered=%u status=%d applied=%d elapsed_ms=%u",
     seq,camera,mode==3?"hdr":"fnf",c.reference,c.rendered,rc,applied,ms);
}
static int run_child(uint32_t camera,int packet,int output,uint32_t *elapsed){
 if(camera==0&&prop_on(TALKMAN_TEMP_PROP))
  LOG("ARC_SENSOR_TEMP source=T20 reason=default-pipe");
 char in[40],out[40];
 snprintf(in,sizeof(in),"/proc/self/fd/%d",packet);snprintf(out,sizeof(out),"/proc/self/fd/%d",output);
 const char *dcc=camera?"/vendor/etc/camera/windows-front.dcc":"/vendor/etc/camera/windows-rear.dcc";
 const char *nvm=camera?"/data/vendor/camera/windows-owner-front-parsed-nvm.bin":"/data/vendor/camera/windows-owner-parsed-nvm.bin";
 /* R02: original Windows 3A metadata (Results3A AWB incl. gamma) when enabled. */
 int awbfd=-1,gammafd=-1;struct talkman_3a_live l;int r3=read_3a(camera,&l);
 if(!r3&&l.gamma_valid){
  uint8_t rec[132]={0};uint32_t h[4]={camera,l.sequence,l.frame,113};memcpy(rec,h,16);memcpy(rec+16,l.compact,113);
  if(prop_on("persist.camera.talkman.arcdump")){
   int t=mfd_with("d",rec,132);if(t>=0){dump(camera?"/data/vendor/camera/arc-dump-front.awb":"/data/vendor/camera/arc-dump-rear.awb",t,132);close(t);}
   t=mfd_with("d",l.gamma,256);if(t>=0){dump(camera?"/data/vendor/camera/arc-dump-front.gamma":"/data/vendor/camera/arc-dump-rear.gamma",t,256);close(t);}
  }
  if(prop_on("persist.camera.talkman.arcawb")){awbfd=mfd_with("arc-awb",rec,132);gammafd=mfd_with("arc-gamma",l.gamma,256);}
 }
 LOG("ARC_3A camera=%u status=%d frame=%u cct=%u gains=%u/%u/%u gamma=%u age_ms=%llu passed=%d",camera,r3,r3?0:l.frame,r3?0:l.cct,
  r3?0:l.gains_q8[0],r3?0:l.gains_q8[1],r3?0:l.gains_q8[2],r3?0:l.gamma_valid,r3?0ull:(unsigned long long)((now_us()-l.time_us)/1000u),awbfd>=0&&gammafd>=0);
 if(prop_on("persist.camera.talkman.arcdump")){struct stat st;if(!fstat(packet,&st))dump(camera?"/data/vendor/camera/arc-dump-front.packet":"/data/vendor/camera/arc-dump-rear.packet",packet,(size_t)st.st_size);}
 enum arcfast_mode fast=fast_mode();
 uint64_t start=now_ms();pid_t pid=fork();
 if(pid<0){if(awbfd>=0)close(awbfd);if(gammafd>=0)close(gammafd);return 20;}
 if(!pid){
  fcntl(packet,F_SETFD,0);fcntl(output,F_SETFD,0);
  int null=open("/dev/null",O_RDWR);if(null>=0){dup2(null,0);dup2(null,1);dup2(null,2);}
  if(awbfd>=0&&gammafd>=0){
   char a[40],g[40];snprintf(a,sizeof(a),"/proc/self/fd/%d",awbfd);snprintf(g,sizeof(g),"/proc/self/fd/%d",gammafd);
   fcntl(awbfd,F_SETFD,0);fcntl(gammafd,F_SETFD,0);
   execl(ARC_EXE,ARC_EXE,ICAROS_IMAGE,CRT_IMAGE,dcc,nvm,out,"--raw-file",in,"--awb-file",a,"--gamma-file",g,(char *)NULL);_exit(127);
  }
  execl(ARC_EXE,ARC_EXE,ICAROS_IMAGE,CRT_IMAGE,dcc,nvm,out,"--raw-file",in,(char *)NULL);_exit(127);
 }
 if(awbfd>=0)close(awbfd);if(gammafd>=0)close(gammafd);
 int status=0;
 struct arc_wait_stats stats={0};
 int rc=arc_wait(pid,start,TIMEOUT_MS,&status,render_wait(camera,fast),&stats);
 if(rc!=21)*elapsed=(uint32_t)(now_ms()-start);
 if(!rc)rc=!WIFEXITED(status)?23:(WEXITSTATUS(status)?100+WEXITSTATUS(status):0);
 log_worker(ARC_EXE,"default",pid,fast,&stats,*elapsed,0,rc);
 return rc;
}
/* E8: hardware JPEG of an ARC render. A fresh helper process per photo (crash/hang isolation, bounded by
 * TALKMAN_HWJPEG_TIMEOUT_MS); the three memfds are inherited by number. 0 = ok, see talkman_hwjpeg_protocol.h. */
static int run_hwjpeg(int nv12,int jpeg,int params,uint32_t *elapsed){
 uint64_t start=now_ms();pid_t pid=fork();
 if(pid<0)return 20;
 if(!pid){
  char a[16],b[16],c[16];
  fcntl(nv12,F_SETFD,0);fcntl(jpeg,F_SETFD,0);fcntl(params,F_SETFD,0);
  snprintf(a,sizeof a,"%d",nv12);snprintf(b,sizeof b,"%d",jpeg);snprintf(c,sizeof c,"%d",params);
  int null=open("/dev/null",O_RDWR);if(null>=0){dup2(null,0);dup2(null,1);dup2(null,2);}
  execl(TALKMAN_HWJPEG_EXE,TALKMAN_HWJPEG_EXE,a,b,c,(char *)NULL);_exit(127);
 }
 int status=0;struct arc_wait_stats stats={0};
 int rc=arc_wait(pid,start,TALKMAN_HWJPEG_TIMEOUT_MS,&status,ARCFAST_ON,&stats);
 *elapsed=(uint32_t)(now_ms()-start);
 if(!rc)rc=!WIFEXITED(status)?23:(WEXITSTATUS(status)?100+WEXITSTATUS(status):0);
 return rc;
}
#include "talkman_arc_hal_lsc.inc"
static unsigned arc_lsc_preset(unsigned camera,const uint32_t *h);
#include "arc_windows_lsc.inc"
#include "talkman_arc_worker_mgr.inc"

/* Run3A 0x45237e passes the settings AWB input to 0x4977b8.
 * Require agreement with the v2 record: EV-only words can contain ISO
 * in the same bits. Never infer a preset from a high ISO or the live VF. */
static unsigned arc_lsc_preset(unsigned camera,const uint32_t *h)
{
 const struct arc_frame_v2 *f=&wmgr_active_f2;
 if(!wmgr_active_f2_valid || f->camera!=camera || !(f->has_ev_awb&2u) ||
    f->flash_power || f->raw_ns!=(((uint64_t)h[11]<<32)|h[10]) ||
    f->awb_mode<1 || f->awb_mode>4 || TALKMAN_ARC_W8_AWB(h[8])!=f->awb_mode ||
    !prop_on("persist.vendor.camera.talkman.re16.arclscwb"))return 0;
 return f->awb_mode;
}

/* Called only for a single full-size v1 app capture. Keep explicit packet
 * gains and legacy gain derivation intact when the HAL record is missing. */
static __attribute__((noinline)) int arc_bind_frame(int fd,unsigned camera,uint32_t *hd)
{
 struct arc_frame f;
 uint32_t isp;
 if(!arc_frame_match(arc_frames,ARC_FRAME_SLOTS,camera,hd,&f,&isp)){
  LOG("RE16_ARC_FRAME camera=%u raw_ns=%llu source=unmatched",camera,
      (unsigned long long)hd[11]<<32|hd[10]);
  return 0;
 }
 const uint32_t gains[2]={f.ag,f.dg};
 if(pwrite(fd,gains,sizeof gains,48)!=sizeof gains)return -1;
 hd[12]=f.ag;hd[13]=f.dg;
 isp_q8[isp_n++]=isp;
 LOG("RE16_ARC_FRAME camera=%u frame=%u raw_ns=%llu et_ns=%llu iso=%u source=%s ag=%u dg=%u ispQ8=%u",
     camera,f.frame,(unsigned long long)f.raw_ns,(unsigned long long)f.exposure_ns,
     f.iso,f.registers?"registers-pix":"iso",f.ag,f.dg,isp);
 return 1;
}

static __attribute__((noinline)) int arc_bind_frame_v2(int fd,unsigned camera,uint32_t *hd)
{
 struct arc_frame_v2 f2;
 uint32_t isp=256;
 if(hd[12]||hd[13])return 0;
 if(!arc_frame_v2_match(arc_frames_v2,ARC_FRAME_V2_SLOTS,camera,hd,TALKMAN_ARC_W8_ISO(hd[8]),&f2,&isp))
  return 0;
 const uint32_t gains[2]={f2.ag,f2.dg};
 if(pwrite(fd,gains,sizeof gains,48)!=sizeof gains)return -1;
 hd[12]=f2.ag;hd[13]=f2.dg;
 if(isp_n<3)isp_q8[isp_n++]=isp;
 if((f2.has_ev_awb&3u)&&(hd[8]>>24)!=0xE5u){
  uint32_t iso=TALKMAN_ARC_W8_ISO(hd[8]);
  uint32_t awb_bits=(f2.has_ev_awb&2u)&&f2.awb_mode<=9u?((uint32_t)(f2.awb_mode+1u)<<12):0u;
  uint32_t ev_bits=(f2.has_ev_awb&1u)?(((uint32_t)(uint8_t)f2.ev_sixths)<<16):0u;
  uint32_t w8=(0xE5u<<24)|ev_bits|awb_bits|(iso&(awb_bits?0xfffu:0xffffu));
  if(pwrite(fd,&w8,sizeof w8,8*4)==sizeof w8)hd[8]=w8;
 }
 wmgr_active_f2=f2;
 wmgr_active_f2_valid=1;
 static const char *const src_names[3]={"iso-split","f3-pix4","sof-ack"};
 LOG("RE16_ARC_WIN1TO1_FRAME camera=%u frame=%u raw_ns=%llu et_ns=%llu iso=%u source=%s ag=%u dg=%u ispQ8=%u flash=%u",
     camera,f2.frame,(unsigned long long)f2.raw_ns,(unsigned long long)f2.exposure_ns,
     f2.iso,src_names[f2.source<3u?f2.source:0u],f2.ag,f2.dg,isp,f2.flash_power);
 return 1;
}

static int derive_gains_win1to1(int fd,uint32_t camera,uint32_t *hd)
{
 if(hd[12]||hd[13]){if(isp_n<3)isp_q8[isp_n++]=256;return 0;}
 uint32_t iso=TALKMAN_ARC_W8_ISO(hd[8]);
 uint32_t ag=256,dg=256,isp=256;
 if(!talkman_arc_win_gain_split(camera,iso,0,&ag,&dg,&isp))return 1;
 uint32_t q[2]={ag,dg};
 if(pwrite(fd,q,8,12*4)!=8)return 6;
 hd[12]=ag;hd[13]=dg;
 if(isp_n<3)isp_q8[isp_n++]=isp;
 LOG("RE16_ARC_WIN1TO1_GAIN camera=%u iso=%u ag=%u dg=%u ispQ8=%u source=win-0x48ee84",
     camera,iso,ag,dg,isp);
 return 0;
}

static void arc_update_win_iso_word(int fd,uint32_t camera,uint32_t *hd,uint32_t isp)
{
 uint32_t win_iso=talkman_arc_win_iso_value(camera,hd[12],hd[13],isp);
 if(!win_iso)return;
 uint32_t mask=((hd[8]>>24)==0xE5u)?(TALKMAN_ARC_W8_AWB(hd[8])>=0?0xfffu:0xffffu):0xffffffffu;
 if(win_iso>mask){
  LOG("RE16_ARC_WIN1TO1_ISO_CLAMP camera=%u win_iso=%u mask=%u awb=%d",
      camera,win_iso,mask,TALKMAN_ARC_W8_AWB(hd[8]));
  win_iso=mask;
 }
 uint32_t nw=(hd[8]&~mask)|win_iso;
 if(nw!=hd[8]&&pwrite(fd,&nw,sizeof nw,8*4)==sizeof nw)
  hd[8]=nw;
}

static int arc_live_windows_lsc_fd(unsigned camera)
{
 struct talkman_win_lsc_live live;
 if(!talkman_win_lsc_live_read(talkman_win_lsc_live_path(camera),camera,
                               now_us(),ARC_WIN_LSC_MAX_AGE_US,&live))
  return -1;
 float packed[ARC_WIN_LSC_FLOATS];
 talkman_win_lsc_live_pack(camera,live.gains,packed);
 int fd=mfd_with("arc-live-win-lsc",packed,sizeof(packed));
 if(fd>=0)
  LOG("RE16_ARC_WIN1TO1_LSC camera=%u source=live-windows-stateful frame=%u cct=%u gainQ8=%u iir=%u",
      camera,live.frame,live.cct,live.gain_q8,live.iir_active);
 return fd;
}

/* NOT 1:1 with Windows. The DNG reader is a separate executable, so do
 * not advertise its capability based on the supervisor version alone. */
static int dng_board_reader(void){
 pid_t pid=fork();
 if(pid<0)return 0;
 if(!pid){execl(DNG_EXE,DNG_EXE,"--frameboard-v1",(char *)NULL);_exit(127);}
 int status;
 while(waitpid(pid,&status,0)<0)if(errno!=EINTR)return 0;
 return WIFEXITED(status)&&WEXITSTATUS(status)==0;
}

int main(void){
 /* NOT 1:1 with Windows: lower ARC render priority (nice +5, <= sched_upmigrate_min_nice=9)
  * behind persist.vendor.camera.talkman.re16.camsched=1. Applied before stock exec and forks
  * so every render helper and talkman-icaros-worker inherits it. */
 struct talkman_camsched_state camsched=TALKMAN_CAMSCHED_STATE_INIT;
 (void)talkman_camsched_apply(&camsched,TALKMAN_CAMSCHED_ROLE_RENDER,"TalkmanWindowsARC","talkman-icarosd");
 /* With the trial disabled, use the deployed v19 service byte for byte. */
 if(!prop_on(ARC_WINFAST2_PROP)&&!prop_on(TALKMAN_DNG_SHADING_PROP)&&!prop_on(TALKMAN_DNG_PREVIEW_PROP)&&
    !(prop_on(FRONT_DNG_PROP)&&prop_on("persist.vendor.camera.talkman.re16.dngwin"))&&
    !prop_on(TALKMAN_TEMP_PROP)&&!prop_on(ARC_GAIN_PROP)&&!prop_on(ARC_DIAG_PROP)&&
    !prop_on(ARC_FRAME_PROP)&&!prop_on(ARC_RAW_LSC_PROP)&&!prop_on(ARC_LSC_PROP)&&!prop_on(ARC_WIN_3A_PROP)&&!prop_on(TALKMAN_ARC_HAL_LSC_PROP)&&!prop_on(ARC_DIRECT_PROP)&&!prop_on(ARC_APP_FAST_PROP)&&!prop_on(ARC_VIDEO_START_PROP)&&!prop_on(TALKMAN_REAR_STILL_PROPERTY)&&!prop_on(ARC_HWJPEG_PROP)&&!prop_on(ARC_FRONT_COLOR_PROP)&&!prop_on(ARC_WORKER_PROP)&&!prop_on(ARC_WIN1TO1_PROP)&&!prop_on(TALKMAN_ARC_FACE_PROP)&&!prop_on(TALKMAN_FNF_PROP)&&!cover_mode()&&!prop_on(ARC_RICH_ON_PROP)){
  execl("/vendor/bin/talkman-icaros-stock","/vendor/bin/talkman-icarosd",(char *)NULL);
  LOG("ARC_SENSOR_TEMP stock-exec-error errno=%d",errno);
  return 127;
 }
 signal(SIGPIPE,SIG_IGN);
 int board_dng=fb_enabled()&&dng_board_reader();
 int board_ready=0;
 /* One process per connection; parent reaps handlers and persistent worker via
  * SIGCHLD self-pipe + waitpid (no SIG_IGN, preventing PID-reuse races and
  * releasing parent-owned boost immediately if a handler dies). */
 const int supervise=prop_on(ARC_WORKER_PROP);
 if(wmgr_init_signals(supervise))return 70;
 if(geteuid()==0&&(setgroups(0,NULL)||setgid(1006)||setuid(1006)))return 67;
 wmgr_startup_reset_boost();
 int server=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);if(server<0)return 68;
 struct sockaddr_un address={.sun_family=AF_UNIX};strcpy(address.sun_path,TALKMAN_ARC_SOCKET);
 umask(0007);unlink(TALKMAN_ARC_SOCKET);
 if(bind(server,(void *)&address,sizeof(address))||listen(server,2))return 69;
 /* cameraserver (1047) connects; group camera write is granted below. */
 chmod(TALKMAN_ARC_SOCKET,0666);
 /* Aparat Lumia processes its stills in the background (R02): apps cannot
  * reach /data/vendor/camera, so a second abstract-namespace listener accepts
  * app UIDs. The service only computes on caller-supplied memfds. */
 int apps=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);
 struct sockaddr_un abstract={.sun_family=AF_UNIX};const char aname[]="talkman_arc";
 memcpy(abstract.sun_path+1,aname,sizeof(aname)-1);
 socklen_t alen=(socklen_t)(offsetof(struct sockaddr_un,sun_path)+1+sizeof(aname)-1);
 if(apps>=0&&(bind(apps,(void *)&abstract,alen)||listen(apps,2))){close(apps);apps=-1;}
 const int listen_lsc=supervise||prop_on(TALKMAN_DNG_SHADING_PROP)||prop_on(ARC_FRAME_PROP)||prop_on(TALKMAN_ARC_HAL_LSC_PROP)||prop_on(ARC_FRONT_COLOR_PROP)||prop_on(ARC_WIN1TO1_PROP);
 if(supervise){
  hal_lifecycle_cb=wmgr_on_lifecycle;
  hal_activity_cb=wmgr_on_activity;
 }
 int hal_lsc=listen_lsc?open_hal_lsc_socket():-1;
 if(listen_lsc)
  LOG("RE16_ARC_HAL_LSC socket=%s errno=%d",hal_lsc>=0?"ready":"unavailable",hal_lsc>=0?0:errno);
 LOG("ARC_SERVICE_READY pid=%d socket=%s apps=%s arcworker=%d",getpid(),TALKMAN_ARC_SOCKET,apps>=0?"@talkman_arc":"none",prop_on(ARC_WORKER_PROP));
 for(;!g_daemon_stop;){
  if(!board_ready&&fb_enabled())board_ready=fb_advertise(FB_ARC_READER)&&
      (!board_dng||fb_advertise(FB_DNG_READER));
  struct pollfd pf[5]={{server,POLLIN,0},{apps,POLLIN,0},{hal_lsc,POLLIN,0},{g_wmgr.ready_fd,POLLIN,0},{g_sigchld_pipe[0],POLLIN,0}};
  if(!supervise){
   if(poll(pf,3,-1)<0){if(errno==EINTR)continue;return 70;}
   if(hal_lsc>=0)receive_hal_lsc(hal_lsc);
  }else{
   int pr=poll(pf,5,wmgr_poll_timeout_ms());
   if(g_daemon_stop)break;
   if(pr<0){if(errno==EINTR){wmgr_drain_sigchld_pipe();wmgr_reap_children();continue;}wmgr_stop("poll-error",1);return 70;}
   if(pf[4].revents&POLLIN){wmgr_drain_sigchld_pipe();wmgr_reap_children();}
   /* NOT 1:1 with Windows. OPEN may replace the worker and recycle its
    * pipe fd. Consume this poll's event before handling a new OPEN. */
   const int fast=prop_on(ARC_WINFAST2_PROP);
   if(fast&&g_wmgr.ready_fd>=0&&(pf[3].revents&(POLLIN|POLLHUP|POLLERR)))wmgr_on_ready_fd();
   if(hal_lsc>=0&&(pf[2].revents&POLLIN))receive_hal_lsc(hal_lsc);
   if(!fast&&g_wmgr.ready_fd>=0&&(pf[3].revents&(POLLIN|POLLHUP|POLLERR)))wmgr_on_ready_fd();
   wmgr_tick();
  }
  if(!(pf[0].revents&POLLIN)&&!(pf[1].revents&POLLIN))continue;
  int from_apps=apps>=0&&(pf[1].revents&POLLIN)&&!(pf[0].revents&POLLIN);
  int client=accept4(from_apps?apps:server,NULL,NULL,SOCK_CLOEXEC);if(client<0){if(errno==EINTR)continue;continue;}
  struct ucred peer;socklen_t length=sizeof(peer);
  if(getsockopt(client,SOL_SOCKET,SO_PEERCRED,&peer,&length)||
     (from_apps?peer.uid<10000:(peer.uid!=0&&peer.uid!=1047&&peer.uid!=1006))){close(client);continue;}
  pid_t handler=fork();
  if(handler<0){close(client);continue;}
  if(handler>0){close(client);continue;}
  close(server);if(apps>=0)close(apps);if(hal_lsc>=0)close(hal_lsc);if(g_wmgr.ready_fd>=0){close(g_wmgr.ready_fd);g_wmgr.ready_fd=-1;}
  if(supervise)wmgr_child_reset_signals();else signal(SIGCHLD,SIG_DFL);
  struct timeval tv={60,0};setsockopt(client,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof(tv));
  struct talkman_arc_face_hint face_hint={0};int face_pending=0; /* until the next render request */
  for(;;){
   raw_lsc_active=frame_active=wmgr_active_f2_valid=arc_face_active=0;
   struct talkman_arc_request q;char control[CMSG_SPACE(4*sizeof(int))];
   struct iovec iov={&q,sizeof(q)};struct msghdr m={.msg_iov=&iov,.msg_iovlen=1,.msg_control=control,.msg_controllen=sizeof(control)};
   ssize_t n=recvmsg(client,&m,MSG_CMSG_CLOEXEC);if(n<=0)break;
   const uint64_t deadline=supervise?now_ms()+ARC_WORKER_REQUEST_MS:0;
   int fds[4]={-1,-1,-1,-1};unsigned nfd=0;
   for(struct cmsghdr *c=CMSG_FIRSTHDR(&m);c;c=CMSG_NXTHDR(&m,c))
    if(c->cmsg_level==SOL_SOCKET&&c->cmsg_type==SCM_RIGHTS&&c->cmsg_len>=CMSG_LEN(sizeof(int))&&c->cmsg_len<=CMSG_LEN(4*sizeof(int))){
     nfd=(unsigned)((c->cmsg_len-CMSG_LEN(0))/sizeof(int));memcpy(fds,CMSG_DATA(c),nfd*sizeof(int));}
   struct talkman_arc_reply r={.magic=TALKMAN_ARC_MAGIC,.version=TALKMAN_ARC_VERSION,.sequence=q.sequence,.status=1};
   /* v1: camera, packet+output. v2 (multi-frame): camera|mode<<8|count<<16, count packets + output. */
   uint32_t camera=q.camera&0xff,mode=(q.camera>>8)&0xff,count=q.version==2?(q.camera>>16)&0xff:1;
   /* v2 bit 24 (HDR only): also render the Artistic version into the second half of the output (R14). */
   uint32_t artistic=q.version==2&&mode==3?(q.camera>>24)&1:0;
   /* v4 (R17): v1 + a third memfd {float zoom; uint32 width, height, flags} = Windows ARC zoom (Analyzer only). */
   float zf=0;uint32_t zw=0,zh=0;char zoom[64]={0};
   if(n==(ssize_t)sizeof(q)&&q.magic==TALKMAN_ARC_MAGIC&&q.version==4&&nfd==3&&q.camera<=1&&use_analyzer()){
    uint8_t zb[16];if(pread(fds[2],zb,16,0)==16){memcpy(&zf,zb,4);memcpy(&zw,zb+4,4);memcpy(&zh,zb+8,4);}
    if(zf>=1.0f&&zf<=8.0f&&zw>=64&&zh>=64&&zw<=8192&&zh<=8192&&!(zw&1)&&!(zh&1))snprintf(zoom,sizeof zoom,"%.6f,%u,%u",(double)zf,zw,zh);
   }
   int llf=q.version==2&&camera==0&&mode==9&&count==2&&prop_on("persist.debug.lumia.llf");
   struct stat lsc_stat;
   const int lsc_request=n==(ssize_t)sizeof(q)&&q.version==7&&q.camera==0&&nfd==3&&use_analyzer()&&
                   prop_on(ARC_LSC_PROP)&&!fstat(fds[2],&lsc_stat)&&
                   lsc_stat.st_size==17*13*4*(off_t)sizeof(float);
   /* W10 v10: same two FDs as v1. The sequence is the selected VFE ID.
    * Only an exact N6 binding may render this historical RAW. */
   char zsl_mode[PROP_VALUE_MAX]={0};
   if(q.version==10)__system_property_get("persist.vendor.camera.talkman.re16.zsl",zsl_mode);
   const int history=q.version==10&&n==(ssize_t)sizeof(q)&&from_apps&&nfd==2&&
       q.camera<=1&&q.sequence&&use_analyzer()&&prop_on(ARC_WIN1TO1_PROP)&&
       prop_on("persist.vendor.camera.talkman.re16.zslapp")&&
       (!strcmp(zsl_mode,"2")||(!camera&&!strcmp(zsl_mode,"1")));
   int valid=n==(ssize_t)sizeof(q)&&q.magic==TALKMAN_ARC_MAGIC&&camera<=1&&(history||zoom[0]||lsc_request||
    ((q.version==TALKMAN_ARC_VERSION&&q.camera<=1&&nfd==2)||(q.version==2&&((mode==3&&count==3)||(mode==2&&count==2)||llf)&&nfd==count+1)));
   /* v5 (R19): single still -> the Windows DNG file (variable size) in the output memfd; opt-in
    * persist.camera.talkman.arc_dng=1. Reply width/height = RAW size, output_bytes = DNG size. */
   int dng_req=n==(ssize_t)sizeof(q)&&q.magic==TALKMAN_ARC_MAGIC&&q.version==5&&nfd==2&&q.camera<=1&&prop_on("persist.camera.talkman.arc_dng");
   /* v8 (E8): ARC render NV12 + output memfd + parameter block -> baseline JPEG from the hardware encoder. */
   const int hw_req=n==(ssize_t)sizeof(q)&&q.magic==TALKMAN_ARC_MAGIC&&q.version==TALKMAN_HWJPEG_VERSION&&nfd==3&&from_apps&&prop_on(ARC_HWJPEG_PROP);
   int output_status=0;
   /* B01: the hint is consumed by the next render request, used or not. */
   const int render_req=n==(ssize_t)sizeof(q)&&q.magic==TALKMAN_ARC_MAGIC&&
       (q.version==TALKMAN_ARC_VERSION||q.version==2||q.version==4||q.version==7||q.version==10);
   const int face_taken=render_req&&face_pending;
   if(render_req)face_pending=0;
   if(n==(ssize_t)sizeof(q)&&q.magic==TALKMAN_ARC_MAGIC&&q.version==TALKMAN_ARC_FACE_VERSION&&
      prop_on(TALKMAN_ARC_FACE_PROP)){
    struct stat st;
    r.version=TALKMAN_ARC_FACE_VERSION;
    face_pending=0;
    if(q.camera>1||q.packet_bytes||nfd!=1||fstat(fds[0],&st)||st.st_size!=(off_t)sizeof(face_hint)||
       pread(fds[0],&face_hint,sizeof(face_hint),0)!=(ssize_t)sizeof(face_hint))r.status=2;
    else if(!talkman_arc_face_hint_valid(&face_hint,q.camera))r.status=3;
    else{r.status=0;face_pending=1;}
    LOG("RE16_ARC_FACE seq=%u camera=%u hint=%s count=%u peer=%u",q.sequence,q.camera,
        r.status?"rejected":"kept",r.status?0u:face_hint.count,peer.uid);
   }else
   if(n==(ssize_t)sizeof(q)&&q.magic==TALKMAN_ARC_MAGIC&&q.version==6
      &&q.camera==0&&q.packet_bytes==0&&nfd==0){
    r.version=6;
    r.status=0;
    r.output_bytes=prop_on("persist.camera.talkman.winflash");
    r.width=prop_on(ARC_APP_FAST_PROP)|(prop_on(ARC_VIDEO_START_PROP)<<1)|(prop_on(ARC_LSC_PROP)<<2)|(prop_on(TALKMAN_REAR_STILL_PROPERTY)<<3)|(prop_on(ARC_HWJPEG_PROP)<<4)|((prop_on(ARC_FRAME_PROP)||prop_on(ARC_RAW_LSC_PROP))<<5)|(prop_on(ARC_WIN1TO1_PROP)<<6); /* optional app bits */
    /* W12: reserved v6 height. Recheck W2 before admitting another job. */
    r.height=prop_on("persist.vendor.camera.talkman.re16.shottime") |
             (prop_on("persist.vendor.camera.talkman.re16.fastshot")<<1) |
             (prop_on("persist.vendor.camera.talkman.re16.rawfd")<<2) |
             (prop_on("persist.vendor.camera.talkman.re16.cafwait")<<7) | /* W13: app assure-focus */
             (prop_on(TALKMAN_ARC_FACE_PROP)<<8) | /* B01: v11 face hint accepted */
             (prop_on(ARC_RICH_ON_PROP)<<9) | /* B04a: app may request TMultiframeMode 10 */
             /* NOT 1:1 with Windows: relay opt-in flags to the unprivileged app. */
             (prop_on("persist.vendor.camera.talkman.re16.winexif")<<10) |
             (prop_on("persist.vendor.camera.talkman.re16.winpro")<<11) |
             (prop_on(ARC_WINFAST2_PROP)<<12);
    // Only the HAL-internal, non-native, full RAW session can defer JPEG.
    char native[PROP_VALUE_MAX]={0}, history_mode[PROP_VALUE_MAX]={0};
    __system_property_get("persist.vendor.camera.talkman.re16.nativemodes",native);
    __system_property_get("persist.vendor.camera.talkman.re16.zsl",history_mode);
    if(prop_on("persist.vendor.camera.talkman.re16.arcjpegonce") &&
       prop_on(ARC_HWJPEG_PROP) && prop_on(ARC_WIN1TO1_PROP) && use_analyzer() &&
       prop_on("persist.camera.talkman.windowsarc") && prop_on("persist.camera.talkman.fullraw") &&
       prop_on("persist.camera.talkman.windowsgeometry") &&
       !prop_on("persist.camera.talkman.nativemodes") && (!native[0] || !strcmp(native,"0")) &&
       (!history_mode[0] || !strcmp(history_mode,"0"))) r.height|=64;
    if(prop_on("persist.vendor.camera.talkman.re16.arcbackground")){
     r.height&=~64u;
     uint64_t kb=0;
     int err=0;
     r.height|=8;
     if(read_memavailable_kb(&kb,&err) && kb>=ARC_WORKER_MIN_AVAIL_MEM_KB+196608u)
      r.height|=(kb>=ARC_WORKER_MIN_AVAIL_MEM_KB+294912u?2u:1u)<<4;
    }
   }else if(dng_req&&(output_status=talkman_arc_output_fd_status(fds,nfd,1,NULL))){
    r.status=output_status;
    LOG("ARC_DNG seq=%u camera=%u status=%u reason=output-fd-identity peer=%u",q.sequence,camera,r.status,peer.uid);
   }else if(dng_req){
    uint32_t w=0,h=0;isp_n=0;memset(isp_q8,0,sizeof isp_q8);int check=check_packet(fds[0],camera,q.packet_bytes,&w,&h,0,0,0,0);
    if(check)r.status=10+check;
    else if(ftruncate(fds[1],0))r.status=19;
    else{
     int map=!camera&&talkman_arc_lsc_geometry(0,w,h)&&prop_on(TALKMAN_DNG_SHADING_PROP)?
             find_dng_lsc(fds[0]):-1;
     copied_bytes=0;
     r.status=run_pipe_z(DNG_EXE,camera,&fds[0],1,fds[1],0,0,&r.elapsed_ms,NULL,0,NULL,map,0);
     if(map>=0)close(map);
    }
    if(!r.status){r.output_bytes=(uint32_t)copied_bytes;r.width=w;r.height=h;}
    LOG("ARC_DNG seq=%u camera=%u status=%u size=%ux%u bytes=%u elapsed_ms=%u peer=%u",q.sequence,camera,r.status,w,h,r.output_bytes,r.elapsed_ms,peer.uid);
   }else
   /* v3: Windows Nips3A bracketing (R14). camera|TMultiframeMode<<8 (0xff = query only), one memfd
    * receives the worker's live CBracketing state (talkman_bracketing_live). */
   if(n==(ssize_t)sizeof(q)&&q.magic==TALKMAN_ARC_MAGIC&&q.version==3&&nfd==1&&camera<=1){
    unsigned want=mode;r.status=0;
    if(want!=0xff){int f=open("/data/vendor/camera/windows-bracketing-mode",O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC,0644);
     char v[8];int len=snprintf(v,sizeof v,"%u",want);if(f<0||write(f,v,len)!=len)r.status=2;if(f>=0)close(f);}
    int in=open(camera?"/data/vendor/camera/windows-bracketing-front.bin":"/data/vendor/camera/windows-bracketing-rear.bin",O_RDONLY|O_CLOEXEC);
    char buf[8192];ssize_t got=in>=0?read(in,buf,sizeof buf):-1;if(in>=0)close(in);
    if(got<=0)r.status=r.status?r.status:3;
    else if(ftruncate(fds[0],got)||pwrite(fds[0],buf,got,0)!=got)r.status=4;
    else r.output_bytes=(uint32_t)got;
    static unsigned last=0x100;if(want!=last){LOG("BRACKETING_MODE camera=%u mode=%u status=%u peer=%u",camera,want,r.status,peer.uid);if(want!=0xff)last=want;}
   }else if(hw_req){
    struct talkman_hwjpeg_params hp;struct stat observed[4],so;uint64_t t0=now_ms();
    r.version=TALKMAN_HWJPEG_VERSION;
    memset(&hp,0,sizeof hp);
    const int fd_status=talkman_arc_output_fd_status(fds,nfd,1,observed);
    /* The original NV12/parameters must survive failure for the app's
     * software fallback. Never truncate an aliased or unknown output. */
    int safe_output=fd_status==0;
    if(fd_status)r.status=fd_status==13?13:11;
    else if(observed[2].st_size!=(off_t)sizeof hp||
       pread(fds[2],&hp,sizeof hp,0)!=(ssize_t)sizeof hp)r.status=11;
    else if(hwj_check_params(&hp,(uint64_t)observed[0].st_size))r.status=12;
    else{
     uint64_t jpeg_start=prop_on(ARC_DIAG_PROP)?now_us():0;
     const int timing=prop_on("persist.vendor.camera.talkman.re16.shottime");
     if(timing)LOG("RE16_SHOT_TIME stage=hwjpeg_begin us=%llu seq=%u",(unsigned long long)now_us(),q.sequence);
     r.status=run_hwjpeg(fds[0],fds[1],fds[2],&r.elapsed_ms);
     if(timing)LOG("RE16_SHOT_TIME stage=hwjpeg_end us=%llu seq=%u status=%u",(unsigned long long)now_us(),q.sequence,r.status);
     if(jpeg_start)LOG("RE16_ARC_TIME seq=%u jpeg_us=%llu status=%u",q.sequence,
         (unsigned long long)(now_us()-jpeg_start),r.status);
     if(!r.status){
      if(fstat(fds[1],&so)){r.status=14;safe_output=0;}
      else if(so.st_size<4||so.st_size>(off_t)((uint64_t)hp.dst_w*hp.dst_h*3/2+65536))r.status=14;
     }
     if(!r.status){r.output_bytes=(uint32_t)so.st_size;r.width=hp.dst_w;r.height=hp.dst_h;}
    }
    if(r.status&&safe_output)ftruncate(fds[1],0);
    LOG("RE16_HWJPEG seq=%u status=%u win=%ux%u dst=%ux%u q=%u bytes=%u ms=%u service_ms=%u peer=%u",q.sequence,r.status,hp.win_w,hp.win_h,hp.dst_w,hp.dst_h,hp.quality,
        r.output_bytes,r.elapsed_ms,(unsigned)(now_ms()-t0),peer.uid);
   }else if(valid&&llf&&access(LLF_EXE,X_OK)){
    /* The optional owner-built LLF worker is unavailable. Keep the existing
     * exec failure status, but do not modify packet gains or truncate output. */
    r.status=100u+127u;
    LOG("ARC_REQUEST seq=%u camera=%u pipe=LowLightFusion frames=%u status=%u reason=renderer-unavailable errno=%d peer=%u",
        q.sequence,camera,count,r.status,errno,peer.uid);
   }else if(valid&&(output_status=talkman_arc_output_fd_status(fds,nfd,count,NULL))){
    r.status=output_status;
    LOG("ARC_REQUEST seq=%u camera=%u frames=%u status=%u reason=output-fd-identity peer=%u",q.sequence,camera,count,r.status,peer.uid);
   }else if(valid){
    int trace=fast_mode()!=ARCFAST_OFF;
    uint64_t request_start=trace?now_us():0;
    uint32_t w=0,h=0,w2=0,h2=0;int check=0;int output=fds[count];isp_n=0;memset(isp_q8,0,sizeof isp_q8);
    /* W2: when arcwin1to1=1 is combined with legacy arclsc=1, the APK sends v7
     * (lsc_request) for rear single stills. Let arcwin1to1 win over v7 too; when
     * arcwin1to1=0, lsc_request keeps its exact pre-W2 path. */
    const int win1to1=prop_on(ARC_WIN1TO1_PROP)&&(q.version==TALKMAN_ARC_VERSION||lsc_request||history)&&count==1&&!zoom[0]&&use_analyzer();
    const int live_gain=camera==0&&count==1&&(zoom[0]||use_analyzer())&&
        (prop_on(ARC_GAIN_PROP)||(!zoom[0]&&prop_on(ARC_WIN_3A_PROP)&&!access(DIRECT_ANALYZER_EXE,X_OK)));
    const int want_frame=(from_apps||win1to1)&&
        ((q.version==TALKMAN_ARC_VERSION&&(prop_on(ARC_FRAME_PROP)||win1to1))||((lsc_request||history)&&win1to1))&&
        count==1&&!zoom[0]&&use_analyzer()&&(win1to1||!access(DIRECT_ANALYZER_EXE,X_OK));
    const int shot_time=prop_on("persist.vendor.camera.talkman.re16.shottime");
    if(shot_time)
     LOG("RE16_SHOT_TIME stage=raw_daemon us=%llu seq=%u",(unsigned long long)now_us(),q.sequence);
    for(unsigned k=0;k<count&&!check;k++){check=check_packet(fds[k],camera,q.packet_bytes,&w2,&h2,llf,live_gain,want_frame,win1to1);if(!check&&k&&(w2!=w||h2!=h))check=7;w=w2;h=h2;}
    if(shot_time)LOG("RE16_SHOT_TIME stage=packet_checked us=%llu seq=%u frames=%u status=%d",
                     (unsigned long long)now_us(),q.sequence,count,check);
    if(lsc_request&&(w!=5344||h!=3744)&&!check)check=8;
    if(history){
     if(!check&&(!wmgr_active_f2_valid||wmgr_active_f2.frame!=q.sequence||
                 wmgr_active_f2.flash_power||!talkman_arc_lsc_geometry(camera,w,h)))check=9;
     LOG("RE16_ZSL_APP frame=%u raw_ns=%llu reason=%s",q.sequence,
         wmgr_active_f2_valid?(unsigned long long)wmgr_active_f2.raw_ns:0ULL,
         check?"metadata-mismatch":"bound");
    }
    if(face_taken&&!check&&face_hint.count){
     uint64_t raw_ns=0;
     if(pread(fds[0],&raw_ns,sizeof raw_ns,40)!=sizeof raw_ns)raw_ns=0;
     if(talkman_arc_face_match(&face_hint,camera,raw_ns)&&use_analyzer()){
      arc_face_box[0]=face_hint.left;arc_face_box[1]=face_hint.top;
      arc_face_box[2]=face_hint.width;arc_face_box[3]=face_hint.height;
      arc_face_active=1;
     }
     LOG("RE16_ARC_FACE seq=%u camera=%u raw_ns=%llu matched=%d roi=%.4f,%.4f,%.4f,%.4f",q.sequence,camera,
         (unsigned long long)raw_ns,arc_face_active,(double)face_hint.left,(double)face_hint.top,
         (double)face_hint.width,(double)face_hint.height);
    }
    uint64_t packet_us=trace?now_us()-request_start:0;
    if(check)r.status=check==9?1001:10+check;
    else if(ftruncate(output,0))r.status=19;
    else{
     if(count>1){
      if(artistic&&fast_mode()==ARCFAST_SECOND){
       void *shared=mmap(NULL,sizeof(*hdr_temperature),PROT_READ|PROT_WRITE,
                         MAP_SHARED|MAP_ANONYMOUS,-1,0);
       if(shared!=MAP_FAILED)hdr_temperature=shared;
       else LOG("ARC_HDR_TEMP_FALLBACK seq=%u errno=%d",q.sequence,errno);
      }
      int paired=0;
      if(artistic&&prop_on("persist.camera.talkman.hdr_pair")){
       size_t one=(size_t)w*h*3/2;
       int pair_status=ftruncate(output,(off_t)(2*one))?19:
          run_pipe(HDR_EXE,camera,fds,count,output,w,h,&r.elapsed_ms,"Both",0);
       paired=pair_status==0;
       LOG("ARC_HDR_PAIR seq=%u status=%d elapsed_ms=%u fallback=%d",
           q.sequence,pair_status,r.elapsed_ms,!paired);
       if(paired)LOG("ARC_ARTISTIC seq=%u camera=%u status=0 elapsed_ms=%u shared=1",
                     q.sequence,camera,r.elapsed_ms);
      }
      if(!paired){
       uint32_t first_ms=0;
       if(ftruncate(output,(off_t)w*h*3/2))r.status=19;
       else r.status=run_pipe(mode==3?HDR_EXE:llf?LLF_EXE:FNF_EXE,camera,fds,count,output,w,h,&first_ms,NULL,0);
       r.elapsed_ms+=first_ms;
      }
      if(!paired&&!r.status&&artistic){
       /* Second original run on the same bracket with Config[Artistic]; any failure keeps Natural only. */
       uint32_t e2=0;size_t one=(size_t)w*h*3/2;int a=ftruncate(output,(off_t)(2*one))?19:run_pipe(HDR_EXE,camera,fds,count,output,w,h,&e2,"Artistic",one);
       r.elapsed_ms+=e2;
       if(a){if(ftruncate(output,(off_t)one))r.status=19;artistic=0;}
       LOG("ARC_ARTISTIC seq=%u camera=%u status=%d elapsed_ms=%u",q.sequence,camera,a,e2);
      }
      if(hdr_temperature){
       munmap(hdr_temperature,sizeof(*hdr_temperature));
       hdr_temperature=NULL;
      }
      if(!r.status&&!llf)cover_apply(camera,mode,fds,count,output,w,h,&r.elapsed_ms,deadline,q.sequence);
     }else if(zoom[0]){
      w=zw;h=zh; /* output = the scaler's LowRes target */
      if(ftruncate(output,(off_t)w*h*3/2))r.status=19;
      else r.status=run_pipe_z(ANALYZER_EXE,camera,&fds[0],1,output,w,h,&r.elapsed_ms,NULL,0,zoom,-1,0);
      LOG("ARC_ZOOM seq=%u camera=%u zoom=%s status=%u",q.sequence,camera,zoom,r.status);
     }else if(use_analyzer()){
      if(ftruncate(output,(off_t)w*h*3/2))r.status=19;
      else {
       int hal_grid=-1;
       /* Live LSC may already describe a later exposure. Use the selected RAW
        * or the HAL grid indexed by that same timestamp. */
       if(!history&&win1to1&&talkman_arc_lsc_geometry(camera,w,h)){
        hal_grid=arc_live_windows_lsc_fd(camera);
        if(hal_grid>=0)raw_lsc_active=1;
       }
       if(hal_grid<0&&(from_apps||win1to1)&&(!lsc_request||win1to1)&&(q.version==TALKMAN_ARC_VERSION||win1to1)&&
          talkman_arc_lsc_geometry(camera,w,h)&&(prop_on(ARC_RAW_LSC_PROP)||win1to1)&&
          (win1to1||!access(DIRECT_ANALYZER_EXE,X_OK))){
        hal_grid=arc_raw_lsc_fd(fds[0],camera);
        raw_lsc_active=hal_grid>=0;
        if(win1to1&&hal_grid>=0)
         LOG("RE16_ARC_WIN1TO1_LSC camera=%u source=raw-qccamcore",camera);
       }
       if(hal_grid<0&&(from_apps||win1to1)&&!lsc_request&&(q.version==TALKMAN_ARC_VERSION||history)&&
          talkman_arc_lsc_geometry(camera,w,h)&&
          (prop_on(camera?ARC_FRONT_COLOR_PROP:TALKMAN_ARC_HAL_LSC_PROP)||win1to1)){
        uint64_t raw_ns=0;
        hal_grid=camera?find_hal_lsc_for_camera(fds[0],&raw_ns,camera):find_hal_lsc(fds[0],&raw_ns);
        LOG("RE16_ARC_HAL_LSC seq=%u raw_ns=%llu grid=%s camera=%u",q.sequence,
            (unsigned long long)raw_ns,hal_grid>=0?"matched":"missing",camera);
       }
       int used_lsc=(win1to1&&hal_grid>=0)?hal_grid:(lsc_request?fds[2]:hal_grid);
       if(history&&used_lsc<0){
        LOG("RE16_ZSL_APP frame=%u reason=no-lsc",q.sequence);
        r.status=1002;
       }else{
       const int warm=supervise?run_persistent_analyzer(camera,fds[0],output,w,h,
               &r.elapsed_ms,used_lsc,q.sequence,deadline):-1;
       if(!warm)r.status=0;
       else if(warm==ARC_JOB_UNCONFIRMED || (deadline && now_ms()>=deadline)){
        // A worker with an outstanding FD may still write. Never launch a second
        // renderer on that descriptor, even if the caller's timeout is longer.
        LOG("RE16_ARC_WORKER_ABORT seq=%u reason=%s",q.sequence,
            warm==ARC_JOB_UNCONFIRMED?"unconfirmed":"deadline");
        r.status=22;
       }else
        r.status=run_analyzer(camera,fds[0],output,w,h,&r.elapsed_ms,used_lsc,deadline);
       }
       if(hal_grid>=0)close(hal_grid);
      }
     }else r.status=run_child(camera,fds[0],output,&r.elapsed_ms);
     struct stat st;
     if(!r.status&&(fstat(output,&st)||st.st_size!=(off_t)w*h*3/2*(artistic?2:1)))r.status=24;
     if(!r.status){r.output_bytes=w*h*3/2*(artistic?2:1);r.width=w;r.height=h;}
    }
    if(shot_time)
     LOG("RE16_SHOT_TIME stage=render_done us=%llu seq=%u status=%u",(unsigned long long)now_us(),q.sequence,r.status);
    if(trace)
     LOG("ARC_STAGE seq=%u camera=%u frames=%u packet_us=%llu request_us=%llu",
         q.sequence,camera,count,(unsigned long long)packet_us,
         (unsigned long long)(now_us()-request_start));
    LOG("ARC_REQUEST seq=%u camera=%u pipe=%s frames=%u status=%u size=%ux%u elapsed_ms=%u peer=%u",q.sequence,camera,
     count==3?"MultiFrame_HDR":llf?"LowLightFusion":count==2?"MultiFrame_FnF":use_analyzer()?"Analyzer":"Default",count,r.status,w,h,r.elapsed_ms,peer.uid);
   }
   for(int i=0;i<4;i++)if(fds[i]>=0)close(fds[i]);
   if(send(client,&r,sizeof(r),MSG_NOSIGNAL)!=(ssize_t)sizeof(r))break;
  }
  close(client);
  _exit(0);
 }
 wmgr_stop("daemon-exit",1);
 return 0;
}
