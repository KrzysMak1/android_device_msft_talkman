/* Original Windows RAW10 BLC/linearization into the actual ISP40 consumer.
 * No sensor programming here; source gains come from its real register tuple.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <string.h>
#include <pthread.h>
#include <dlfcn.h>
#include <sys/system_properties.h>
#include <android/log.h>
#include "front_colour_diag.h"
#include "lsc_client.h"
typedef int (*linear_update_fn)(void *,void *);
typedef int (*linear_config_fn)(void *,const void *);
struct linear_state {void *ctx,*private_state;uint32_t fingerprint;uint64_t last_gain;unsigned reports;};
static unsigned front_colour_reports;
static struct linear_state linear_slots[8];
static pthread_mutex_t linear_guard=PTHREAD_MUTEX_INITIALIZER;
static int linear_prop(const char *key){char value[PROP_VALUE_MAX]={0};__system_property_get(key,value);return value[0]=='1'&&!value[1];}
static uint32_t linear_fnv(const void *ptr,unsigned n){const uint8_t *p=ptr;uint32_t h=2166136261u;for(unsigned i=0;i<n;++i)h=(h^p[i])*16777619u;return h;}
static struct linear_state *linear_find(void *ctx){for(unsigned i=0;i<8;++i)if(linear_slots[i].ctx==ctx)return linear_slots+i;return NULL;}
static int linear_sensor(uint32_t fp){if(fp==0x352a339e||fp==0x519d04c0)return 0;if(fp==0xcb872a85||fp==0xa0973fbe)return 1;return -1;}
static uint64_t linear_gain(unsigned sensor){
 void *handle=dlopen(sensor?"/vendor/lib/libmmcamera_ducati.so":"/vendor/lib/libmmcamera_mot_imx230_longexp.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);if(!handle)return 0;
 uint64_t (*get)(void)=dlsym(handle,sensor?"talkman_ducati_components_q8":"talkman_sensor_components_q8");uint64_t pair=get?get():0;dlclose(handle);return pair;
}
__attribute__((visibility("default")))
void talkman_linear_register(void *ctx,const void *chromatix){
 if(!ctx||!chromatix)return;uint32_t fp=linear_fnv((const uint8_t *)chromatix+0x4080,0x104);
 pthread_mutex_lock(&linear_guard);struct linear_state *s=linear_find(ctx);if(!s)for(unsigned i=0;i<8;++i)if(!linear_slots[i].ctx){s=linear_slots+i;break;}
 if(s){memset(s,0,sizeof(*s));s->ctx=ctx;s->private_state=*(void **)((uint8_t *)ctx+0x312c);s->fingerprint=fp;}pthread_mutex_unlock(&linear_guard);
}
__attribute__((visibility("default")))
int talkman_linear_chromatix(void *ctx,void *data,linear_update_fn original){if(ctx&&data)talkman_linear_register(ctx,*(const void *const *)data);return original(ctx,data);}
__attribute__((visibility("default")))
void talkman_linear_destroy(void *ctx,void *unused,void (*original)(void *)){(void)unused;pthread_mutex_lock(&linear_guard);struct linear_state *s=linear_find(ctx);if(s)memset(s,0,sizeof(*s));pthread_mutex_unlock(&linear_guard);original(ctx);}
__attribute__((visibility("default")))
int talkman_linear_trigger(void *ctx,void *data,linear_update_fn original){
 int changed=0;
 if(ctx&&linear_prop("persist.camera.talkman.winlinear")){
  pthread_mutex_lock(&linear_guard);struct linear_state *s=linear_find(ctx);int sensor=s?linear_sensor(s->fingerprint):-1;pthread_mutex_unlock(&linear_guard);
  uint64_t gain=sensor<0?0:linear_gain((unsigned)sensor);
  pthread_mutex_lock(&linear_guard);s=linear_find(ctx);if(s&&gain&&gain!=s->last_gain){s->last_gain=gain;changed=1;}pthread_mutex_unlock(&linear_guard);
 }
 if(changed){pthread_mutex_lock((pthread_mutex_t *)((uint8_t *)ctx+0x10));*(uint32_t *)((uint8_t *)ctx+0x48)=1;pthread_mutex_unlock((pthread_mutex_t *)((uint8_t *)ctx+0x10));}
 return original(ctx,data);
}
__attribute__((visibility("default")))
int talkman_linear_config(void *private_state,const void *native,linear_config_fn original){
 struct linear_state snapshot={0};pthread_mutex_lock(&linear_guard);
 for(unsigned i=0;i<8;++i)if(linear_slots[i].private_state==private_state){snapshot=linear_slots[i];if(linear_slots[i].reports<32)++linear_slots[i].reports;break;}
 pthread_mutex_unlock(&linear_guard);int sensor=linear_sensor(snapshot.fingerprint);
 if(!snapshot.ctx||sensor<0||!linear_prop("persist.camera.talkman.winlinear")||
    *(uint32_t *)((uint8_t *)snapshot.ctx+0x3128))return original(private_state,native);
 uint64_t gain=linear_gain((unsigned)sensor);if(!gain)return original(private_state,native);
 struct linear_request q={LINEAR_MAGIC,0,(uint32_t)(gain>>32),(uint32_t)gain,0};struct linear_reply r;
 const int front_diag=sensor==1&&front_colour_diag_enabled()&&
     __atomic_fetch_add(&front_colour_reports,1,__ATOMIC_RELAXED)<400;
 const int query=talkman_linear_query((unsigned)sensor,&q,&r);
 if(query){
  if(front_diag)
   __android_log_print(4,"TalkmanWindowsLinear",
       "WIN_FRONT_COLOUR_BLC route=native reason=query AG=%u DG=%u",q.analog_q8,q.digital_q8);
  return original(private_state,native);
 }
 const uint32_t curve_hash=front_diag?linear_fnv(r.curves,sizeof(r.curves)):0;
 int status=original(private_state,r.curves);
 if(front_diag)
  __android_log_print(4,"TalkmanWindowsLinear",
      "WIN_FRONT_COLOUR_BLC route=windows status=%d AG=%u DG=%u RAW10black=%u/%u/%u/%u curveHash=%08x",
      status,q.analog_q8,q.digital_q8,r.black[0],r.black[1],r.black[2],r.black[3],curve_hash);
 if(status&&(snapshot.reports<16||linear_prop("persist.camera.talkman.lscdiag")))
  __android_log_print(4,"TalkmanWindowsLinear","CONSUMED_STOCK_LINEAR sensor=%d analogQ8=%u digitalQ8=%u RAW10black=%u/%u/%u/%u; originalWindows curves and realISP40 pack",sensor,q.analog_q8,q.digital_q8,r.black[0],r.black[1],r.black[2],r.black[3]);
 return status;
}
