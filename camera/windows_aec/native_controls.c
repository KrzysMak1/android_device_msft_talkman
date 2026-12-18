/* Pinned native AEC callback wrappers. Native processing continues for safe
 * fallback; the separately property-gated original Windows controller may
 * replace only the verified SOF exposure publication. */
#define _GNU_SOURCE
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <dlfcn.h>
#include <pthread.h>
#include <time.h>
#include <sys/system_properties.h>
#include "start_policy.h"
#include <android/log.h>
#include "physical_timing.h"
#include "aec_live.h"
#include "aec_startup.h"
#define LOG(...) __android_log_print(4,"TalkmanWindowsAEC",__VA_ARGS__)
typedef int (*set_fn)(void *,void *,void *);
typedef int (*get_fn)(void *,void *);
typedef void *(*init_fn)(void);
typedef uintptr_t (*destroy_fn)(void *);
static set_fn native_set;static get_fn native_get;static init_fn native_init;static destroy_fn native_destroy;
static uintptr_t (*native_load)(void *);static uintptr_t core_base;
static void *core_handle;static const uint32_t *camera_id;
static pthread_once_t resolve_once=PTHREAD_ONCE_INIT,writer_once=PTHREAD_ONCE_INIT;
struct owned_context {void *object;uint64_t epoch;unsigned counts[94];
 unsigned startup_generation,startup_ready,startup_queried,startup_sof;};
static struct owned_context contexts[4];static uint64_t next_epoch;
static pthread_mutex_t guard=PTHREAD_MUTEX_INITIALIZER;
static uint32_t word(const void *p,unsigned offset){uint32_t v;memcpy(&v,(const uint8_t *)p+offset,4);return v;}
static uint64_t now_us(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return(uint64_t)t.tv_sec*1000000u+t.tv_nsec/1000u;}
static void resolve(void){
 core_handle=dlopen("libmmcamera2_q3a_core.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);if(!core_handle)return;
 void *fn=dlsym(core_handle,"aec_process");Dl_info info={0};
 if(!fn||!dladdr(fn,&info)||!info.dli_fbase||(uintptr_t)fn-(uintptr_t)info.dli_fbase!=0x28441u)return;
 uintptr_t base=(uintptr_t)info.dli_fbase;
 void *load=dlsym(core_handle,"stock_aec_LNLaSpx");if((uintptr_t)load!=base+0x29945u)return;
 if((uintptr_t)dlsym(core_handle,"aec_set_parameters")!=base+0x25929u||
    (uintptr_t)dlsym(core_handle,"aec_get_parameters")!=base+0x27d41u||
    (uintptr_t)dlsym(core_handle,"aec_init")!=base+0x295a1u||
    (uintptr_t)dlsym(core_handle,"aec_destroy")!=base+0x29469u)return;
 native_set=(set_fn)(base+0x25929u);native_init=(init_fn)(base+0x295a1u);
 native_get=(get_fn)(base+0x27d41u);
 native_destroy=(destroy_fn)(base+0x29469u);native_load=load;
 camera_id=dlsym(core_handle,"g_current_camera_id");core_base=base;
}
struct capture {uint32_t magic,version,camera,type,context,result;uint64_t epoch,time;
 uint32_t parameter_prefix[4];uint8_t before[0x9854],after[0x9854];};
static struct capture queue[8];static unsigned head,tail,pending,written,captured;static int writer_ready;
static pthread_mutex_t queue_guard=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ready=PTHREAD_COND_INITIALIZER;
static void *write_loop(void *unused){
 (void)unused;struct capture *r=malloc(sizeof(*r));if(!r)return NULL;
 for(;;){pthread_mutex_lock(&queue_guard);while(!pending)pthread_cond_wait(&ready,&queue_guard);
  *r=queue[tail];tail=(tail+1)%8;--pending;pthread_mutex_unlock(&queue_guard);
  char path[180];snprintf(path,sizeof(path),"/data/vendor/camera/aec-control-%d-%llu-camera%u-type%u-%u.bin",getpid(),(unsigned long long)r->epoch,r->camera,r->type,++written);
  int fd=open(path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);if(fd<0)continue;
  size_t left=sizeof(*r);const uint8_t *data=(const void *)r;
  while(left){ssize_t n=write(fd,data,left);if(n<0&&errno==EINTR)continue;if(n<=0)break;data+=n;left-=n;}close(fd);
  LOG("NATIVE_AEC_CONTROL_CAPTURE camera=%u type=%u epoch=%u complete=%d file=%s",r->camera,r->type,(unsigned)r->epoch,!left,path);
 }
 return NULL;
}
static void start_writer(void){pthread_t thread;if(!pthread_create(&thread,NULL,write_loop,NULL)){pthread_detach(thread);writer_ready=1;}}
static int set_control(void *parameter,void *out,void *ctx){
 char value[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.aecprobe",value);
 unsigned slot=4,type=94;uint64_t epoch=0;struct capture *record=NULL;
 if(parameter&&ctx&&out&&value[0]=='3'&&!value[1]&&camera_id&&*camera_id<2){
  type=word(parameter,0);pthread_mutex_lock(&guard);
  for(unsigned i=0;i<4;++i)if(contexts[i].object==ctx&&type<94&&contexts[i].counts[type]<((type==2||type==35||type==42)?8u:3u)){slot=i;epoch=contexts[i].epoch;break;}
  pthread_mutex_unlock(&guard);
  if(slot<4){pthread_once(&writer_once,start_writer);
   if(writer_ready&&!pthread_mutex_trylock(&queue_guard)){
    if(pending<8&&captured<512){record=queue+head;memset(record,0,sizeof(*record));record->magic=0x32434541;record->version=2;record->camera=*camera_id;record->type=type;record->context=(uintptr_t)ctx;record->epoch=epoch;record->time=now_us();memcpy(record->parameter_prefix,parameter,8);if(type==2||type==8||type==35||type==42||type==76||type==83)record->parameter_prefix[2]=word(parameter,8);memcpy(record->before,ctx,sizeof(record->before));}
    if(!record)pthread_mutex_unlock(&queue_guard);
   }
  }
 }
 int tracked=0,reconfigure=0;uint64_t owner_epoch=0;
 if(parameter&&ctx){
  pthread_mutex_lock(&guard);
  for(unsigned i=0;i<4;++i){
   if(contexts[i].object!=ctx)continue;
   tracked=1;owner_epoch=contexts[i].epoch;
   if(word(parameter,0)==40){++contexts[i].startup_generation;contexts[i].startup_ready=0;}
   if(word(parameter,0)==57)contexts[i].startup_sof=1;
  }
  pthread_mutex_unlock(&guard);
  reconfigure=tracked&&word(parameter,0)==40;
 }
 if(reconfigure)talkman_aec_mode_close_v1(ctx);
 int result=native_set(parameter,out,ctx);
 if(reconfigure&&result){
  pthread_mutex_lock(&guard);
  for(unsigned i=0;i<4;++i){
   if(contexts[i].object==ctx&&contexts[i].epoch==owner_epoch)contexts[i].startup_ready=1;
  }
  pthread_mutex_unlock(&guard);
 }
 if(reconfigure&&result)talkman_aec_mode_event_v1(ctx,40);
 if(tracked)talkman_windows_aec_native(ctx,word(parameter,0),parameter,out,result);
 if(record){record->result=(uint32_t)result;memcpy(record->after,ctx,sizeof(record->after));
  pthread_mutex_lock(&guard);int keep=contexts[slot].object==ctx&&contexts[slot].epoch==epoch&&(!contexts[slot].counts[type]||memcmp(record->before,record->after,sizeof(record->before)));
  if(keep)++contexts[slot].counts[type];pthread_mutex_unlock(&guard);
  if(keep){head=(head+1)%8;++pending;++captured;pthread_cond_signal(&ready);}pthread_mutex_unlock(&queue_guard);}
 return result;
}
static int get_control(void *parameter,void *ctx){
 uint64_t epoch=0;unsigned generation=0;
 if(parameter&&ctx&&word(parameter,0)==10&&camera_id&&*camera_id==1){
  pthread_mutex_lock(&guard);
  for(unsigned i=0;i<4;++i){struct owned_context *c=contexts+i;
   if(c->object==ctx&&c->startup_generation==1&&c->startup_ready&&
      !c->startup_sof&&!c->startup_queried){c->startup_queried=1;epoch=c->epoch;generation=c->startup_generation;break;}
  }
  pthread_mutex_unlock(&guard);
 }
 int result=native_get(parameter,ctx),saved_errno=errno,applied=0;
 if(epoch&&result==1){
  void *h=dlopen("/vendor/lib/libmmcamera_ducati.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);
  struct ducati_sensor_lib *(*open_library)(void)=h?dlsym(h,"sensor_open_lib"):NULL;
  const struct ducati_sensor_lib *library=open_library?open_library():NULL;
  pthread_mutex_lock(&guard);
  for(unsigned i=0;i<4;++i){const struct owned_context *c=contexts+i;
   if(c->object==ctx&&c->epoch==epoch&&c->startup_generation==generation&&c->startup_ready&&!c->startup_sof){
    if(talkman_legacy_start(1)&&talkman_windows_aec_mode_v1()==2)
     applied=aec_start_apply_seed(ctx,parameter,library,1);
    else applied=aec_start_apply(ctx,parameter,library);
    break;
   }
  }
  pthread_mutex_unlock(&guard);
  if(h)dlclose(h);
 }
 if(applied==2)LOG("RE16_FRONT_START_AE_INIT source=Windows-CResults targetUs=15000 lines=%u gain=1.000000",word(parameter,0x20));
 else if(applied){float gain;memcpy(&gain,(uint8_t*)parameter+0xc,4);
  LOG("NATIVE_AEC_STARTUP_PROGRAM camera=1 loaded_sensor_init_registers=true gain=%f lines=%u ordinary_sensor_programming=true metadata_override=false",(double)gain,word(parameter,0x20));}
 errno=saved_errno;
 return result;
}
static void *create_context(void){
 void *ctx=native_init();if(ctx){pthread_mutex_lock(&guard);
  for(unsigned i=0;i<4;++i)if(!contexts[i].object){memset(contexts+i,0,sizeof(contexts[i]));contexts[i].object=ctx;contexts[i].epoch=++next_epoch;break;}
  pthread_mutex_unlock(&guard);}
 return ctx;
}
static uintptr_t destroy_context(void *ctx){
 talkman_aec_mode_close_v1(ctx);
 talkman_windows_aec_close(ctx);
 pthread_mutex_lock(&guard);for(unsigned i=0;i<4;++i)if(contexts[i].object==ctx)memset(contexts+i,0,sizeof(contexts[i]));pthread_mutex_unlock(&guard);
 return native_destroy(ctx);
}
__attribute__((visibility("default")))
uintptr_t aec_load_function(void *table){
 pthread_once(&resolve_once,resolve);
 if(!native_load||!core_base||!table){__android_log_print(6,"TalkmanWindowsAEC","Pinned original AEC callback loader unavailable");return 0;}
 uintptr_t result=native_load(table);uint32_t *t=table;
 if(t[2]!=core_base+0x25929u||t[3]!=core_base+0x27d41u||t[4]!=core_base+0x28441u||t[5]!=core_base+0x295a1u||t[6]!=core_base+0x29469u){LOG("Native AEC table differs; retaining every original callback");return result;}
 t[2]=(uintptr_t)set_control;t[3]=(uintptr_t)get_control;t[5]=(uintptr_t)create_context;t[6]=(uintptr_t)destroy_context;
 LOG("NATIVE_AEC_CALLBACKS original_table_verified=true original_set_get_process_init_destroy_forwarded=true startup=verified-front-init-registers exposure_override=property-gated-original-Windows-AEC");return result;
}
