/* Read-only native AEC boundary observer. No changed settings or hardware I/O.
 * The installed Clark core already depends first on libtalkman_windows_af;
 * its pinned undefined AIS import is renamed to our unique forwarding symbol.
 * Exact pinned process call-site28d50 carries native AEC context in r6.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <dlfcn.h>
#include <time.h>
#include <errno.h>
#include <sys/system_properties.h>
#include <android/log.h>
#include "../sensors/imx230_long_exposure/gain_snapshot.h"
#include "physical_timing.h"
#define LOG(...) __android_log_print(4,"TalkmanWindowsAEC",__VA_ARGS__)
static pthread_once_t original_once=PTHREAD_ONCE_INIT,writer_once=PTHREAD_ONCE_INIT;
static int (*original_cmd)(void *);
static void *ais_handle,*core_handle;
static const void *core_base,*input,*output;
static const uint32_t *camera_id;
static uint32_t get32(const void *p,unsigned o){uint32_t v;memcpy(&v,(const uint8_t *)p+o,4);return v;}
static void resolve_original(void){
 ais_handle=dlopen("/vendor/lib/libAisAdapter.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);
 if(ais_handle){void *fn=dlsym(ais_handle,"ais_adapter_cmd");Dl_info info={0};if(fn&&dladdr(fn,&info)&&info.dli_fbase&&info.dli_fname&&strstr(info.dli_fname,"libAisAdapter.so")&&(uintptr_t)fn-(uintptr_t)info.dli_fbase==0xc25u)original_cmd=fn;}
}
static void resolve_core(void){
 if(core_base)return;
 core_handle=dlopen("libmmcamera2_q3a_core.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);if(!core_handle)return;
 void *fn=dlsym(core_handle,"aec_process");Dl_info info={0};
 if(!fn||!dladdr(fn,&info)||!info.dli_fbase||(uintptr_t)fn-(uintptr_t)info.dli_fbase!=0x28441u)return;
 input=dlsym(core_handle,"gInputStats");output=dlsym(core_handle,"gOutputStats");camera_id=dlsym(core_handle,"g_current_camera_id");core_base=info.dli_fbase;
}
struct capture {
 uint32_t magic,version,camera,frame,context,packet[6];uint64_t monotonic_us;
 struct talkman_gain_snapshot gain;
 uint8_t native_context[0x9854],native_input[61636],native_output[2300];
};
static struct capture queued[8];static unsigned head,tail,pending,captured[2],written;
static pthread_mutex_t queue_guard=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t queue_ready=PTHREAD_COND_INITIALIZER;
static int writer_ready;
static uint64_t now_us(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return(uint64_t)t.tv_sec*1000000u+t.tv_nsec/1000u;}
static pthread_mutex_t timing_guard=PTHREAD_MUTEX_INITIALIZER;
static struct talkman_aec_timing timing[2];
static void *timing_owner[2];
static struct talkman_aec_timing modes[2];
static void *mode_owner[2];
__attribute__((visibility("hidden")))
void talkman_aec_mode_event_v1(void *ctx,unsigned operation){
 if(!ctx||operation!=40)return;
 resolve_core();if(!core_base)return;
 struct talkman_aec_timing t={.version=3,
  .line_length=get32(ctx,0x43b0),.vt_clock=get32(ctx,0x43ac),
  .frame_length=get32(ctx,0x4398),.monotonic_us=now_us()};
 /* Sensor-config clocks remain valid until this actual native context is
  * destroyed/reconfigured. Manual AE stops automatic frame callbacks; never
  * fabricate an AEC frame or periodically refresh the configuration time. */
 /* Native global camera_id can still name the previous camera during the
  * front configuration callback, and stays dormant with manual AE. The two
  * pinned sensors have disjoint real LL/VT/FLL tuples; require one match. */
 unsigned matches=0,profile=2;for(unsigned i=0;i<2;++i)if(talkman_timing_mode_valid(i,t.line_length,t.vt_clock,t.frame_length)){profile=i;++matches;}
 if(matches!=1)return;t.profile=profile;
 pthread_mutex_lock(&timing_guard);for(unsigned i=0;i<2;++i)if(mode_owner[i]==ctx&&i!=profile){memset(modes+i,0,sizeof(modes[i]));mode_owner[i]=NULL;}modes[profile]=t;mode_owner[profile]=ctx;pthread_mutex_unlock(&timing_guard);
}
__attribute__((visibility("hidden")))
void talkman_aec_mode_close_v1(void *ctx){
 pthread_mutex_lock(&timing_guard);
 for(unsigned i=0;i<2;++i){
  if(mode_owner[i]==ctx){memset(modes+i,0,sizeof(modes[i]));mode_owner[i]=NULL;}
  /* A closed or reconfigured context cannot certify its old AUTO clocks. */
  if(ctx&&timing_owner[i]==ctx){memset(timing+i,0,sizeof(timing[i]));timing_owner[i]=NULL;}
 }
 pthread_mutex_unlock(&timing_guard);
}
static void publish_timing(void *packet,void *ctx,uintptr_t caller){
 resolve_core();
 if(!core_base||!input||!output||!camera_id||!packet||!ctx||
    caller-(uintptr_t)core_base!=0x28d50u)return;
 unsigned profile=*camera_id;
 if(profile>1||get32(packet,4)!=3||get32(packet,12)!=(uintptr_t)input||
    get32(packet,20)!=(uintptr_t)output||get32(packet,0)!=get32(ctx,0x8dc8))return;
 struct talkman_aec_timing t={.version=1,.profile=profile,.frame=get32(ctx,0x7ee8),
  .lines=get32(ctx,0x12e4),.line_length=get32(ctx,0x43b0),.vt_clock=get32(ctx,0x43ac),
  .frame_length=get32(ctx,0x4398),.monotonic_us=now_us()};
 if(!t.frame||!t.lines||!talkman_timing_mode_valid(profile,t.line_length,t.vt_clock,t.frame_length))return;
 pthread_mutex_lock(&timing_guard);timing[profile]=t;timing_owner[profile]=ctx;pthread_mutex_unlock(&timing_guard);
}
__attribute__((visibility("default")))
int talkman_aec_timing_v1(unsigned profile,uint64_t start,uint64_t now,unsigned lines,
 struct talkman_aec_timing *out){
 if(profile>1||!out)return 1;
 struct talkman_aec_timing t;pthread_mutex_lock(&timing_guard);t=timing[profile];pthread_mutex_unlock(&timing_guard);
 uint32_t us;if(talkman_timing_exposure(&t,profile,start,now,lines,&us))return 2;
 *out=t;return 0;
}
__attribute__((visibility("default")))
int talkman_aec_mode_v1(unsigned profile,uint64_t start,uint64_t now,
 struct talkman_aec_timing *out){
 if(profile>1||!out)return 1;
 struct talkman_aec_timing t;pthread_mutex_lock(&timing_guard);t=modes[profile];int live=mode_owner[profile]!=NULL;pthread_mutex_unlock(&timing_guard);
 static unsigned reports;char value[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.aecprobe",value);
 if(value[0]=='4'&&!value[1]&&reports++<8)LOG("AEC_MANUAL_MODE profile=%u live=%d version=%u LL=%u VT=%u FLL=%u configUs=%llu startUs=%llu nowUs=%llu",profile,live,t.version,t.line_length,t.vt_clock,t.frame_length,(unsigned long long)t.monotonic_us,(unsigned long long)start,(unsigned long long)now);
 uint32_t us;
 if(!live||t.version!=3||talkman_program_exposure(&t,profile,start,now,1,&us)){
  static uint64_t failure_start[2];static unsigned failure_count;
  pthread_mutex_lock(&timing_guard);int report=failure_start[profile]!=start&&failure_count<64;
  if(report){failure_start[profile]=start;++failure_count;}pthread_mutex_unlock(&timing_guard);
  if(report)LOG("AEC_MANUAL_MODE_UNAVAILABLE profile=%u live=%d version=%u LL=%u VT=%u FLL=%u configUs=%llu startUs=%llu nowUs=%llu",profile,live,t.version,t.line_length,t.vt_clock,t.frame_length,(unsigned long long)t.monotonic_us,(unsigned long long)start,(unsigned long long)now);
  return 2;
 }
 *out=t;return 0;
}
static void *write_loop(void *unused){
 (void)unused;struct capture *record=malloc(sizeof(*record));if(!record)return NULL;
 for(;;){pthread_mutex_lock(&queue_guard);while(!pending)pthread_cond_wait(&queue_ready,&queue_guard);memcpy(record,queued+tail,sizeof(*record));tail=(tail+1)%8;--pending;pthread_mutex_unlock(&queue_guard);
  char path[160];snprintf(path,sizeof(path),"/data/vendor/camera/aec-native-camera%u-frame%u-%u.bin",record->camera,record->frame,++written);
  int fd=open(path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);if(fd<0){LOG("AEC_CAPTURE_FILE_ERROR errno=%d",errno);continue;}
  const uint8_t *p=(const uint8_t *)record;size_t left=sizeof(*record);while(left){ssize_t n=write(fd,p,left);if(n<0&&errno==EINTR)continue;if(n<=0)break;p+=n;left-=n;}close(fd);
  LOG("AEC_NATIVE_CAPTURE camera=%u frame=%u bytes=%u complete=%d file=%s",record->camera,record->frame,(unsigned)sizeof(*record),!left,path);
 }
 return NULL;
}
static void start_writer(void){pthread_t thread;if(!pthread_create(&thread,NULL,write_loop,NULL)){pthread_detach(thread);writer_ready=1;}}
static void observe(void *packet,void *ctx,uintptr_t caller){
 char value[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.aecprobe",value);if(value[0]!='1'||value[1])return;
 resolve_core();if(!core_base||!input||!output||!camera_id||!packet||!ctx||caller-(uintptr_t)core_base!=0x28d50u)return;
 static unsigned reports;unsigned camera=*camera_id;if(reports++<6)LOG("AEC_BOUNDARY camera=%u command=%u inputMatch=%d outputMatch=%d frame=%u",camera,get32(packet,4),get32(packet,12)==(uintptr_t)input,get32(packet,20)==(uintptr_t)output,get32(ctx,0x7ee8));
 if(camera>1||get32(packet,4)!=3||get32(packet,12)!=(uintptr_t)input||get32(packet,20)!=(uintptr_t)output||get32(packet,0)!=get32(ctx,0x8dc8))return;
 uint32_t frame=get32(ctx,0x7ee8);if(frame<25||frame>10000)return;
 pthread_once(&writer_once,start_writer);if(!writer_ready||pthread_mutex_trylock(&queue_guard))return;
 if(captured[camera]>=4||pending>=8){pthread_mutex_unlock(&queue_guard);return;}
 struct capture *r=queued+head;memset(r,0,sizeof(*r));r->magic=0x31434541;r->version=1;r->camera=camera;r->frame=frame;r->context=(uintptr_t)ctx;r->monotonic_us=now_us();memcpy(r->packet,packet,sizeof(r->packet));
 void *lib=dlopen(camera?"/vendor/lib/libmmcamera_ducati.so":"/vendor/lib/libmmcamera_mot_imx230_longexp.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);
 if(lib){int(*get)(struct talkman_gain_snapshot *)=dlsym(lib,camera?"talkman_ducati_gain_snapshot_v1":"talkman_sensor_gain_snapshot_v1");if(get)get(&r->gain);dlclose(lib);}
 memcpy(r->native_context,ctx,sizeof(r->native_context));memcpy(r->native_input,input,sizeof(r->native_input));memcpy(r->native_output,output,sizeof(r->native_output));
 ++captured[camera];head=(head+1)%8;++pending;pthread_cond_signal(&queue_ready);pthread_mutex_unlock(&queue_guard);
}
__attribute__((visibility("hidden")))
int talkman_aec_ais_dispatch(void *packet,void *ctx,uintptr_t caller){
 pthread_once(&original_once,resolve_original);
 if(!original_cmd){__android_log_print(6,"TalkmanWindowsAEC","Pinned native AIS forwarding unavailable");return -1;}
 int result=original_cmd(packet);publish_timing(packet,ctx,caller&~(uintptr_t)1);observe(packet,ctx,caller&~(uintptr_t)1);return result;
}
