/* Original owner-calibrated temporal gamma -> pinned native ISP44 DMI queue.
 * Math and socket I/O remain off MCT. All metadata/diagnostic copies are made
 * by the original queue/trigger after the same DMI payload has been replaced.
 * No physical applied-frame assertion; source_frame identifies real BG stats.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <dlfcn.h>
#include <sys/system_properties.h>
#include <android/log.h>
#include "gamma_snapshot.h"
#include "windows_base_gamma.h"
#include "windows_tone_index.h"
#include "../windows_aec/tone_diag_gate.h"
#include "windows_la40_pack.h"
#define LOG(...) __android_log_print(4,"TalkmanWindowsGamma",__VA_ARGS__)
typedef int (*gamma_three_fn)(void *,void *,void *);
typedef int (*gamma_two_fn)(void *,void *);
typedef void (*gamma_done_fn)(void *,void *);
struct gamma_state {
 void *context,*private_state;uint32_t fingerprint,session,last_frame;
 struct tone_aec aec;uint64_t aec_time;
 int bpc_windows;
 int last_index,overridden,needs_restore,queued;unsigned reports,diag_reports;
};
static struct gamma_state gamma_slots[8];
static pthread_mutex_t gamma_guard=PTHREAD_MUTEX_INITIALIZER;

/* No session tag in a VFE list. Only accept one unambiguous active session,
 * including split VFE contexts which agree on the same active profile & mode.
 * bpc_windows: 0=off, 1=F4 rear static SMIApp, 2=N1 rear+front dynamic AutoTuner. */
static uint32_t talkman_bpc44_query(int *mode_out)
{
 uint32_t session=0;
 int mode=0;
 pthread_mutex_lock(&gamma_guard);
 for(unsigned i=0;i<8;i++){
  const struct gamma_state *s=gamma_slots+i;
  if(!s->context)continue;
  if(!s->bpc_windows||!s->session||(session&&s->session!=session)||(mode&&s->bpc_windows!=mode)){
   session=0;
   mode=0;
   break;
  }
  session=s->session;
  mode=s->bpc_windows;
 }
 pthread_mutex_unlock(&gamma_guard);
 if(mode_out)*mode_out=mode;
 return session;
}

uint32_t talkman_bpc44_session(void)
{
 return talkman_bpc44_query(NULL);
}

int talkman_bpc44_mode(void)
{
 int mode=0;
 (void)talkman_bpc44_query(&mode);
 return mode;
}
static pthread_mutex_t la40_guard=PTHREAD_MUTEX_INITIALIZER;
static struct talkman_re16_la40_lut la40_latest;

static void la40_publish_tone(unsigned profile,uint32_t session,uint32_t frame,
                              int32_t tone_index,uint32_t total_gain_q8,uint64_t now_us){
 struct talkman_re16_la40_lut snap={
  .version=TALKMAN_RE16_LA40_LUT_VERSION,.profile=profile,.session=session,
  .frame=frame,.mono_us=now_us,.source=2u,.tone_index=tone_index,
 };
 windows_la40_synth_tone_lut(tone_index,total_gain_q8,snap.lut_y);
 pthread_mutex_lock(&la40_guard);
 la40_latest=snap;
 pthread_mutex_unlock(&la40_guard);
}

__attribute__((visibility("default")))
int talkman_re16_gamma_la40_snapshot_v1(struct talkman_re16_la40_lut *out){
 if(!out)return 1;
 pthread_mutex_lock(&la40_guard);
 *out=la40_latest;
 pthread_mutex_unlock(&la40_guard);
 return out->version==TALKMAN_RE16_LA40_LUT_VERSION?0:1;
}
static uint32_t gamma_word(const void *p,unsigned offset){uint32_t value;memcpy(&value,(const uint8_t *)p+offset,4);return value;}
static uint32_t gamma_fnv(const void *p,unsigned bytes){const uint8_t *s=p;uint32_t h=2166136261u;for(unsigned i=0;i<bytes;i++)h=(h^s[i])*16777619u;return h;}
static int gamma_property(const char *key){char v[PROP_VALUE_MAX]={0};__system_property_get(key,v);return v[0]=='1'&&!v[1];}
static uint64_t gamma_now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return(uint64_t)t.tv_sec*1000000u+t.tv_nsec/1000u;}
static struct gamma_state *gamma_find(void *context){for(unsigned i=0;i<8;i++)if(gamma_slots[i].context==context)return gamma_slots+i;return NULL;}
static int gamma_profile(uint32_t fingerprint){
 if(fingerprint==0x352a339e||fingerprint==0x519d04c0)return 0;
 if(fingerprint==0xcb872a85||fingerprint==0xa0973fbe)return 1;return -1;
}
uint64_t talkman_tone_components(unsigned profile){
 void *h=dlopen(profile?"/vendor/lib/libmmcamera_ducati.so":"/vendor/lib/libmmcamera_mot_imx230_longexp.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);if(!h)return 0;
 uint64_t(*get)(void)=dlsym(h,profile?"talkman_ducati_components_q8":"talkman_sensor_components_q8");uint64_t value=get?get():0;dlclose(h);return value;
}
static int gamma_ordinary(void *context,void *private){
 uint32_t tone=gamma_word(context,0x3114);
 /* Actual pinned Gamma44 controls: manual tonemap0; table3e80, contrast3e94,
  * effect3ea0, bestshot3ea8, AEC curve latch3ec8. Original native init was executed in a
  * private RAM fixture and returns 0/5/0/0/0 with tonemapFAST1. */
 uint16_t aec_curve=*(const uint16_t *)((const uint8_t *)private+0x3ec8);
 /* The AEC supplied gamma flag becomes1 during ordinary AUTO on both
  * sensors. Its high byte is the native three-write counter, NOT a scene
  * identifier. Preserve that native fallback path and reject unknown flags. */
 return (tone==1||tone==2)&&!gamma_word(private,0x3e80)&&
  gamma_word(private,0x3e94)==5&&!gamma_word(private,0x3ea0)&&
  !gamma_word(private,0x3ea8)&&(aec_curve&255u)<=1&&(aec_curve>>8)<=3;
}
static int gamma_snapshot_for(void *context,void *private,struct gamma_state *owner,struct talkman_gamma_snapshot *out){
 if(!context||!private)return 1;
 pthread_mutex_lock(&gamma_guard);struct gamma_state *s=gamma_find(context);if(s)*owner=*s;pthread_mutex_unlock(&gamma_guard);
 if(!gamma_property("persist.camera.talkman.wingamma"))return 1;
 int profile=gamma_profile(owner->fingerprint);
 if(!owner->context||owner->private_state!=private||!owner->session||profile<0||!gamma_ordinary(context,private))return 1;
 uint64_t gains=talkman_tone_components((unsigned)profile);
 if(!gains||talkman_gamma_lookup((unsigned)profile,owner->session,gains,out))return 2;
 uint64_t now=gamma_now();
 if(out->version!=1||out->profile!=(unsigned)profile||out->session!=owner->session||!out->frame||out->reserved||
    !out->source_us||now<out->source_us||now-out->source_us>250000u||
    out->analog_q8!=(uint32_t)(gains>>32)||out->digital_q8!=(uint32_t)gains||
    out->analog_q8<256||out->analog_q8>(profile?4096u:2048u)||out->digital_q8<256||out->digital_q8>65535)return 3;
 for(unsigned c=0;c<3;c++)for(unsigned i=0;i<256;i++){
  unsigned v=out->rgb_vfe[c*256+i];
  if(v>4095||(i&&v<out->rgb_vfe[c*256+i-1])||(c&&v!=out->rgb_vfe[i]))return 4;
 }
 return 0;
}
/* An explicit reference index isolates the stock branch for optical A/B.
 * Temporal Windows gamma keeps priority; special/manual native modes are excluded. */
static int gamma_base_reference(void *context,void *private,const struct gamma_state *owner,
                                uint32_t *frame,uint32_t *windows_frame){
 *frame=*windows_frame=0;
 if(!context||!private||owner->private_state!=private||!owner->session||
    gamma_profile(owner->fingerprint)<0||!gamma_ordinary(context,private))return -1;
 char value[PROP_VALUE_MAX]={0};
 __system_property_get("persist.camera.talkman.wingammabase",value);
 int index=windows_base_gamma_index(value);
 if(index>=0)return index;
 if(!gamma_property("persist.camera.talkman.wingammaauto"))return -1;
 uint64_t now=gamma_now();
 if(!owner->aec_time||now<owner->aec_time||now-owner->aec_time>250000u)return -1;
 uint64_t gains=talkman_tone_components((unsigned)gamma_profile(owner->fingerprint));
 if(!tone_gain_matches(gains>>32,(uint32_t)gains,owner->aec.gain))return -1;
 *frame=owner->aec.frame;
 struct windows_tone_sample tone;
 if(talkman_tone_sample((unsigned)gamma_profile(owner->fingerprint),owner->session,&owner->aec,now,&tone)){
  *windows_frame=tone.source_frame;
  return tone.index;
 }
 /* NOT 1:1 with Windows. In matched mode leave the native queue alone
  * instead of selecting a Windows curve with Clark's exposure index. */
 return tone_re16_mode()==2?-1:owner->aec.index;
}
static int gamma_pack(uint8_t output[3076],const uint16_t curves[768]){
 void *h=dlopen("/vendor/lib/libmmcamera_isp_gamma44.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);if(!h)return 1;
 void *store=dlsym(h,"gamma44_store_single_HW_write");
 /* Exact native23e4 packer is5bc bytes before exported29a0, unchanged by
  * the four hooks. LIEF moves both equally. Pin its first32 code bytes. */
 uintptr_t address=store?(uintptr_t)store-0x5bcu:0;
 int status=1;
 if(address&&gamma_fnv((const void *)(address&~1u),32)==0x9936f469u){
  memset(output,0,3076);((void(*)(void *,const uint16_t *))address)(output,curves);status=0;
 }
 dlclose(h);return status;
}
/* Pinned native trigger32xx computes these exact fields from the DMI words.
 * Its AEC-curve latch returns before that block after three writes. Recover
 * only an EMPTY block from the very same successfully queued native payload;
 * never from a requested/source curve, and never across a failed new payload.
 * This reports the submitted DMI, not a physical sensor applied-frame claim.
 * Caller holds the original context mutex. */
static void gamma_queued_metadata(void *context,void *event){
 const void *private_event=(const void *)(uintptr_t)gamma_word(event,20);
 const void *output=private_event?(const void *)(uintptr_t)gamma_word(private_event,4):NULL;
 uint8_t *meta=output?(void *)(uintptr_t)gamma_word(output,0x18):NULL;
 if(!meta||gamma_word(meta,0x57dc)||!gamma_word(context,0x50))return;
 struct gamma_state owner={0};pthread_mutex_lock(&gamma_guard);struct gamma_state *s=gamma_find(context);if(s)owner=*s;pthread_mutex_unlock(&gamma_guard);
 const uint8_t *private=*(const void **)((const uint8_t *)context+0x312c);
 if(!owner.queued||owner.private_state!=private||gamma_profile(owner.fingerprint)<0||
    memcmp(private+0x880,private+0x1480,3072))return;
 uint32_t tone=gamma_word(context,0x3114);if(tone>2)return;
 memcpy(meta+0x57d8,&tone,4);
 for(unsigned c=0;c<3;c++)for(unsigned i=0;i<256;i++){
  float pair[2]={(float)i/255.f,(float)(gamma_word(private+0x1480,((c+1)%3)*1024+i*4)&4095u)/4095.f};
  memcpy(meta+0x57e0+c*4096+i*8,pair,sizeof(pair));
 }
 uint32_t points=256;memcpy(meta+0x57dc,&points,4);
}
__attribute__((visibility("default")))
int talkman_gamma_chromatix(void *module,void *context,void *event,gamma_three_fn original){
 pthread_mutex_lock(&gamma_guard);
 struct gamma_state *prev=gamma_find(context);
 if(prev)prev->bpc_windows=0;
 pthread_mutex_unlock(&gamma_guard);
 int result=original(module,context,event);if(!result||!context||!event)return result;
 const void *chromatix=*(const void **)((uint8_t *)context+0x1c);void *private=*(void **)((uint8_t *)context+0x312c);
 if(!chromatix||!private)return result;
 uint32_t fp=gamma_fnv((const uint8_t *)chromatix+0x4080,0x104),session=gamma_word(event,4)&0xffff0000u;
 /* re16.bpc44=1 (F4): qccamrearsensor +0x502f8 +0x3c98, 56 bytes, rear only.
  * re16.bpc44=2 (N1): dynamic AutoTuner BPC_s6/BCC_s6 +0x3c98/+0x3cd8, rear+front. */
 int bpc=0;
 {
  char bv[PROP_VALUE_MAX]={0};
  int blen=__system_property_get("persist.vendor.camera.talkman.re16.bpc44",bv);
  if(blen==1&&bv[0]=='1'){
   if(gamma_profile(fp)==0&&gamma_fnv((const uint8_t *)chromatix+0x3c98,56)==0xe6b4f93au)
    bpc=1;
  }else if(blen==1&&bv[0]=='2'){
   uint32_t fb=gamma_fnv((const uint8_t *)chromatix+0x3c98,56);
   uint32_t fc=gamma_fnv((const uint8_t *)chromatix+0x3cd8,56);
   if(gamma_profile(fp)>=0&&
      ((fb==0x70f217f6u&&fc==0xe87644f6u)||(fb==0x6b80b9cfu&&fc==0x286ea6cfu)))
    bpc=2;
  }
 }
 pthread_mutex_lock(&gamma_guard);struct gamma_state *s=gamma_find(context);
 if(!s)for(unsigned i=0;i<8;i++)if(!gamma_slots[i].context){s=gamma_slots+i;break;}
 if(s)*s=(struct gamma_state){.context=context,.private_state=private,.fingerprint=fp,.session=session,.bpc_windows=bpc};pthread_mutex_unlock(&gamma_guard);
 if(gamma_property("persist.camera.talkman.gammadiag"))LOG("GAMMA_CONTEXT profile=%d fingerprint=%08x session=%08x tone=%u contrast=%u",gamma_profile(fp),fp,session,gamma_word(context,0x3114),gamma_word(private,0x3e94));
 return result;
}
/* Called only by the optional hook on the pinned Gamma44 AEC callback. */
__attribute__((visibility("default")))
int talkman_gamma_aec(void *module,void *context,void *event,gamma_three_fn original){
 int status=original(module,context,event);
 int need_auto=gamma_property("persist.camera.talkman.wingammaauto");
 int need_la40=gamma_property(TALKMAN_RE16_LA40_PROP);
 if(!context||!event||(!need_auto&&!need_la40))return status;
 struct tone_aec aec={0};
 const void *payload=(const void *)(uintptr_t)gamma_word(event,0x14);
 int valid=status&&tone_aec_decode(payload,&aec);
 uint64_t now=valid?gamma_now():0;
 int pub_profile=-1;uint32_t pub_session=0;
 pthread_mutex_lock(&gamma_guard);
 struct gamma_state *s=gamma_find(context);
 if(s&&s->session==(gamma_word(event,4)&0xffff0000u)){
  if(!valid)s->aec_time=0;
  else if(!s->aec_time||(int32_t)(aec.frame-s->aec.frame)>0){
   s->aec=aec;s->aec_time=now;
   if(need_la40){pub_profile=gamma_profile(s->fingerprint);pub_session=s->session;}
  }
 }
 pthread_mutex_unlock(&gamma_guard);
 if(valid&&need_la40&&pub_profile>=0){
  struct windows_tone_sample tone={0};
  int32_t idx=aec.index;
  uint32_t gain_q8=(uint32_t)(aec.gain*256.0f+0.5f);
  if(talkman_tone_sample((unsigned)pub_profile,pub_session,&aec,now,&tone)){
   idx=tone.index;gain_q8=tone.gain_q8;
  }
  la40_publish_tone((unsigned)pub_profile,pub_session,aec.frame,idx,gain_q8,now);
 }
 return status;
}
__attribute__((visibility("default")))
int talkman_gamma_trigger(void *module,void *context,void *event,gamma_three_fn original){
 if(context){
  pthread_mutex_t *mutex=(void *)((uint8_t *)context+0x10);pthread_mutex_lock(mutex);
  void *private=*(void **)((uint8_t *)context+0x312c);struct gamma_state owner={0};struct talkman_gamma_snapshot q;
  int why=gamma_snapshot_for(context,private,&owner,&q),valid=!why;
  int index=-1;
  if(!valid){
   uint32_t source=0,windows_source=0;
   index=gamma_base_reference(context,private,&owner,&source,&windows_source);
   if(index>=0){q.frame=source?source:UINT32_MAX-(uint32_t)index;valid=1;}
  }
  { static unsigned seen[3];int pr=gamma_profile(owner.fingerprint);unsigned p=pr<0?2u:(unsigned)pr;
    if(why&&seen[p]++%900==0){uint64_t g=pr>=0?talkman_tone_components((unsigned)pr):0;
     LOG("GAMMA_DECLINED camera=%d reason=%d sensorAnalogQ8=%u sensorDigitalQ8=%u",pr,why,(unsigned)(g>>32),(unsigned)g);} }
  if((valid&&(!owner.overridden||owner.needs_restore||owner.last_frame!=q.frame||owner.last_index!=index))||
     (!valid&&(owner.overridden||owner.needs_restore))){
   *(uint32_t *)((uint8_t *)context+0x48)=1;
   /* Request a real native queue even when its external-AEC curve is
    * latched after three writes. Keep the flag/table intact, so a declined
    * Windows snapshot queues the original AEC curve. Also restores it when
    * Windows gamma is disabled or its source becomes stale. */
   if(private&&*((uint8_t *)private+0x3ec8)==1)*((uint8_t *)private+0x3ec9)=0;
  }
  pthread_mutex_unlock(mutex);
 }
 int result=original(module,context,event);
 if(result&&context&&event){pthread_mutex_lock((void *)((uint8_t *)context+0x10));gamma_queued_metadata(context,event);pthread_mutex_unlock((void *)((uint8_t *)context+0x10));}
 if(result&&context&&event&&gamma_property("persist.camera.talkman.gammadiag")){
  struct gamma_state owner={0};unsigned report=32;pthread_mutex_lock(&gamma_guard);struct gamma_state *s=gamma_find(context);if(s){owner=*s;report=s->diag_reports++;}pthread_mutex_unlock(&gamma_guard);
  if(owner.context&&report<32){
   const void *private_event=(const void *)(uintptr_t)gamma_word(event,20);
   const void *output=private_event?(const void *)(uintptr_t)gamma_word(private_event,4):NULL;
   const void *meta=output?(const void *)(uintptr_t)gamma_word(output,0x18):NULL;
   LOG("NATIVE_GAMMA_META profile=%d frame_meta=%d points=%u DMI_FNV=%08x tone=%u enable50=%u trigger5c=%u dirty48=%u config4c=%u hdr3ec8=%u",gamma_profile(owner.fingerprint),meta!=NULL,meta?gamma_word(meta,0x57dc):0,gamma_fnv((const uint8_t *)owner.private_state+0x880,3072),gamma_word(context,0x3114),gamma_word(context,0x50),gamma_word(context,0x5c),gamma_word(context,0x48),gamma_word(context,0x4c),*(const uint16_t *)((const uint8_t *)owner.private_state+0x3ec8));
  }
 }
 return result;
}
__attribute__((visibility("default")))
int talkman_gamma_queue(void *context,void *private,gamma_two_fn original){
 struct gamma_state owner={0};struct talkman_gamma_snapshot q;uint8_t packed[3076],old[4608];
 int why=gamma_snapshot_for(context,private,&owner,&q);
 uint32_t source=0,windows_source=0;
 int index=why?gamma_base_reference(context,private,&owner,&source,&windows_source):-1;
 if(index>=0){
  q.profile=(uint32_t)gamma_profile(owner.fingerprint);q.session=owner.session;
  q.frame=source?source:UINT32_MAX-(uint32_t)index;
  windows_base_gamma_select(q.profile,index,q.rgb_vfe);
 }
 int replace=(!why||index>=0)&&!gamma_pack(packed,q.rgb_vfe);
 { /* R01 coverage per camera: which queued ISP gamma tables are original Windows curves and why not */
  static unsigned counts[3][6],total[3];static pthread_mutex_t cg=PTHREAD_MUTEX_INITIALIZER;
  int pr=gamma_profile(owner.fingerprint);unsigned p=pr<0?2u:(unsigned)pr;
  pthread_mutex_lock(&cg);counts[p][replace?0:(why>=1&&why<=4?why:5)]++;
  if(++total[p]>=900){LOG("GAMMA_COVERAGE camera=%d queued=%u original=%u not_ordinary_or_off=%u no_matching_solution=%u stale_or_gain_mismatch=%u bad_curve=%u pack_fail=%u",
   pr,total[p],counts[p][0],counts[p][1],counts[p][2],counts[p][3],counts[p][4],counts[p][5]);total[p]=0;memset(counts[p],0,sizeof counts[p]);}
  pthread_mutex_unlock(&cg);
 }
 if(replace){
  memcpy(old,(uint8_t *)private+0x880,3072);memcpy(old+3072,(uint8_t *)private+0x2080,1536);
  memcpy((uint8_t *)private+0x880,packed+4,3072);memcpy((uint8_t *)private+0x2080,q.rgb_vfe,1536);
 }
 int result=original(context,private);
 if(!result&&replace){memcpy((uint8_t *)private+0x880,old,3072);memcpy((uint8_t *)private+0x2080,old+3072,1536);}
 unsigned report=0;pthread_mutex_lock(&gamma_guard);struct gamma_state *s=gamma_find(context);
 if(s&&s->private_state==private){
  if(result){s->queued=1;s->overridden=replace;s->needs_restore=0;if(replace){s->last_frame=q.frame;s->last_index=index;report=s->reports++;}}
  else {s->queued=0;if(replace)s->needs_restore=1;}
 }
 pthread_mutex_unlock(&gamma_guard);
 if(result&&replace&&source&&(report<12||gamma_property("persist.camera.talkman.gammadiag")))
  LOG("WINDOWS_BASE_GAMMA_AUTO profile=%u session=%08x aecSof=%u index=%d settled=%u aecGain=%.4f DMI_FNV=%08x indexSource=%s windowsSourceFrame=%u",
      q.profile,q.session,source,index,owner.aec.settled,owner.aec.gain,gamma_fnv(packed+4,3072),windows_source?"windows":"clark",windows_source);
 if(result&&replace&&index>=0&&!source&&(report<12||gamma_property("persist.camera.talkman.gammadiag")))
  LOG("WINDOWS_BASE_GAMMA profile=%u session=%08x fixtureIndex=%d DMI_FNV=%08x",
      q.profile,q.session,index,gamma_fnv(packed+4,3072));
 if(result&&replace&&index<0&&(report<12||gamma_property("persist.camera.talkman.gammadiag")))
  LOG("CONSUMED_ORIGINAL_GAMMA profile=%u session=%08x sourceFrame=%u analogQ8=%u digitalQ8=%u DMI_FNV=%08x source=owner_NVM_original_temporal_VFE12 applied_frame_claim=false",q.profile,q.session,q.frame,q.analog_q8,q.digital_q8,gamma_fnv(packed+4,3072));
 return result;
}
__attribute__((visibility("default")))
void talkman_gamma_destroy(void *module,void *context,gamma_done_fn original){
 pthread_mutex_lock(&gamma_guard);struct gamma_state *s=gamma_find(context);if(s)memset(s,0,sizeof(*s));pthread_mutex_unlock(&gamma_guard);original(module,context);
}
