/* Read-only observer of PINNED native Demux40. Original callbacks always run;
 * this code never changes gains, calibration, metadata, or register commands.
 * Diagnostic PROGRAM snapshots carry explicit physical-frame-unbound flags. */
#define _GNU_SOURCE
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <sys/system_properties.h>
#include <android/log.h>
#include "isp_program_snapshot.h"
#define ISPLOG(...) __android_log_print(4,"TalkmanISPProgram",__VA_ARGS__)
typedef int(*isp_three_fn)(void*,void*,void*);
typedef void(*isp_done_fn)(void*,void*);
struct isp_owner {void *context,*private_state;const void *chromatix;uint32_t fingerprint,identity,generation,sequence;uint64_t last_submit_us,overlap_epoch,lifecycle_epoch;unsigned reports,attempts,inflight,lifecycle_active,retiring;struct talkman_isp_program_snapshot latest;};
static struct isp_owner isp_owners[8];static uint32_t isp_generation;
static unsigned isp_context_reports;
static int isp_poisoned;
static pthread_mutex_t isp_guard=PTHREAD_MUTEX_INITIALIZER;
static uint32_t isp_word(const void *p,unsigned at){uint32_t v;memcpy(&v,(const uint8_t*)p+at,4);return v;}
static uint32_t isp_fnv(const void *p,unsigned n){const uint8_t *q=p;uint32_t h=2166136261u;for(unsigned i=0;i<n;i++)h=(h^q[i])*16777619u;return h;}
static uint64_t isp_now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return(uint64_t)t.tv_sec*1000000u+t.tv_nsec/1000u;}
static int isp_enabled(void){char p[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.ispgaincap",p);return p[0]=='1'&&!p[1];}
static int isp_profile(uint32_t fp){if(fp==0x352a339e||fp==0x519d04c0)return 0;if(fp==0xcb872a85||fp==0xa0973fbe)return 1;return -1;}
/* Native ISP uses a session-wide internal stream (0x000f on this blob).
 * Streamon identities differ in the low 16 bits. Never cross a session. */
static int isp_same_session(uint32_t a,uint32_t b){return (a&0xffff0000u)&&!((a^b)&0xffff0000u);}
static struct isp_owner *isp_find(void *p){for(unsigned i=0;i<8;i++)if(isp_owners[i].context==p)return isp_owners+i;return NULL;}
static void isp_invalidate(struct isp_owner *o){memset(&o->latest,0,sizeof(o->latest));o->last_submit_us=0;}
/* Reserve before original(), even before the first chromatix attachment.
 * Tombstones retain counters until every entered callback has returned. If
 * capacity is exhausted, diagnostic publication fails closed for this process. */
static struct isp_owner *isp_reserve(void *context){
 if(!context||isp_poisoned)return NULL;struct isp_owner *o=isp_find(context);if(o)return o;
 for(unsigned i=0;i<8;i++)if(!isp_owners[i].context){if(!++isp_generation)++isp_generation;isp_owners[i]=(struct isp_owner){.context=context,.generation=isp_generation};return isp_owners+i;}
 isp_poisoned=1;return NULL;
}
static void isp_release_retired(struct isp_owner *o){if(o&&(o->retiring||!o->private_state)&&!o->inflight&&!o->lifecycle_active)memset(o,0,sizeof(*o));}
struct isp_lease {uint32_t generation;uint64_t overlap_epoch,lifecycle_epoch;int valid,overlapped;};
static struct isp_lease isp_begin(void *context){
 struct isp_lease l={0};pthread_mutex_lock(&isp_guard);struct isp_owner *o=isp_reserve(context);
 if(o&&context){l.valid=1;l.generation=o->generation;l.overlapped=o->inflight||o->lifecycle_active;
  if(o->inflight){++o->overlap_epoch;isp_invalidate(o);}++o->inflight;
  l.overlap_epoch=o->overlap_epoch;l.lifecycle_epoch=o->lifecycle_epoch;}
 pthread_mutex_unlock(&isp_guard);return l;
}
static uint32_t isp_lifecycle_begin(void *context){
 uint32_t generation=0;pthread_mutex_lock(&isp_guard);struct isp_owner *o=isp_reserve(context);
 if(o&&context){generation=o->generation;++o->lifecycle_epoch;if(o->inflight||o->lifecycle_active)isp_invalidate(o);++o->lifecycle_active;}
 pthread_mutex_unlock(&isp_guard);return generation;
}
static void isp_lifecycle_end(void *context,uint32_t generation,int result){
 pthread_mutex_lock(&isp_guard);struct isp_owner *o=isp_find(context);
 if(o&&generation){if(o->lifecycle_active)--o->lifecycle_active;if(result!=1)isp_invalidate(o);isp_release_retired(o);}
 pthread_mutex_unlock(&isp_guard);
}
static int isp_positive_bits(uint32_t bits){return !(bits>>31)&&(bits&0x7f800000u)!=0x7f800000u&&(bits&0x7fffffffu);}
static int isp_packet_valid(const struct talkman_isp_program_snapshot *p){
 if(!isp_positive_bits(p->requested_bits)||!isp_positive_bits(p->effective_bits)||!isp_positive_bits(p->residual_bits)||!isp_positive_bits(p->factory_bits))return 0;
 float requested,effective,residual,factory;memcpy(&requested,&p->requested_bits,4);memcpy(&effective,&p->effective_bits,4);memcpy(&residual,&p->residual_bits,4);memcpy(&factory,&p->factory_bits,4);
 if(p->flags&TALKMAN_ISP_QUEUE_NEW){double difference=(double)effective*residual-requested;if(difference<0)difference=-difference;if(difference>(double)requested*.00001)return 0;}
 else if(p->requested_bits!=p->effective_bits)return 0;
 for(unsigned i=0;i<4;i++){
  if(!isp_positive_bits(p->balance_bits[i])||!isp_positive_bits(p->applied_bits[i]))return 0;
  float gain;memcpy(&gain,&p->applied_bits[i],4);if(gain>31.99f)return 0;
  float balance,expected_gain;uint32_t expected_bits;memcpy(&balance,&p->balance_bits[i],4);expected_gain=factory*effective;expected_gain*=balance;memcpy(&expected_bits,&expected_gain,4);if(expected_bits!=p->applied_bits[i])return 0;
  unsigned lane=i<2?i:5-i;uint32_t actual=(p->registers[1+lane/2]>>((lane%2)*16))&4095;
  uint32_t expected=(uint32_t)((double)(gain*128.f)+.5);if(actual!=expected)return 0;
 }
 return 1;
}
/* Caller owns the original native mutex. This only updates observer memory. */
static void isp_attach(void *context,void *event){
 const void *chromatix=*(const void**)((const uint8_t*)context+0x1c);void *private=*(void**)((uint8_t*)context+0x312c);if(!chromatix||!private||!isp_word(context,0xc))return;
 uint32_t fp=isp_fnv((const uint8_t*)chromatix+0x4080,0x104),identity=isp_word(event,4);
 int report=0;pthread_mutex_lock(&isp_guard);struct isp_owner *owner=isp_poisoned?NULL:isp_find(context);
 if(owner&&!(!owner->retiring&&owner->private_state==private&&owner->chromatix==chromatix&&owner->fingerprint==fp&&isp_same_session(owner->identity,identity))){
  if(owner->private_state){if(!++isp_generation)++isp_generation;owner->generation=isp_generation;}
  owner->private_state=private;owner->chromatix=chromatix;owner->fingerprint=fp;owner->identity=identity;owner->retiring=0;owner->sequence=owner->reports=owner->attempts=0;isp_invalidate(owner);
 }
 if(isp_enabled()&&isp_context_reports<64){++isp_context_reports;report=1;}
 pthread_mutex_unlock(&isp_guard);
 if(report)ISPLOG("ISP_CONTEXT profile=%d fingerprint=%08x identity=%08x diagnostic_only=true",isp_profile(fp),fp,identity);
}
__attribute__((visibility("default")))
int talkman_isp_streamon(void *module,void *context,void *event,isp_three_fn original){
 uint32_t generation=isp_lifecycle_begin(context);int result=original(module,context,event);if(result&&context&&event){pthread_mutex_lock((void*)((uint8_t*)context+0x10));isp_attach(context,event);pthread_mutex_unlock((void*)((uint8_t*)context+0x10));}isp_lifecycle_end(context,generation,result);return result;
}
__attribute__((visibility("default")))
int talkman_isp_trigger(void *module,void *context,void *event,isp_three_fn original){
 struct isp_lease lease=isp_begin(context);int enabled=isp_enabled(),pre_read=0;uint32_t requested=0,pending=0;
 if(enabled&&context){pthread_mutex_lock((void*)((uint8_t*)context+0x10));pthread_mutex_lock(&isp_guard);struct isp_owner *owner=isp_find(context);
  if(owner&&!isp_poisoned&&!owner->retiring&&owner->private_state&&lease.valid&&owner->generation==lease.generation&&!lease.overlapped&&owner->inflight==1&&!owner->lifecycle_active&&isp_word(context,0xc)&&owner->private_state==*(void**)((uint8_t*)context+0x312c)){requested=isp_word(owner->private_state,0x60);pending=isp_word(context,0x48);pre_read=1;}pthread_mutex_unlock(&isp_guard);pthread_mutex_unlock((void*)((uint8_t*)context+0x10));}
 int result=original(module,context,event);if(!context||!lease.valid)return result;
 struct talkman_isp_program_snapshot p={0};unsigned report=32;int valid=0;
 uint32_t diagnostic[10]={0},program_frame=0;int diagnostic_available=0;
 pthread_mutex_lock((void*)((uint8_t*)context+0x10));pthread_mutex_lock(&isp_guard);struct isp_owner *owner=isp_find(context);
 int exclusive=owner&&!isp_poisoned&&!owner->retiring&&owner->generation==lease.generation&&owner->inflight==1&&!lease.overlapped&&owner->overlap_epoch==lease.overlap_epoch&&owner->lifecycle_epoch==lease.lifecycle_epoch&&!owner->lifecycle_active;
 if(owner&&owner->inflight)--owner->inflight;
 if(!exclusive||!pre_read||!enabled||!isp_enabled()||result!=1||!event){
  if(owner){isp_invalidate(owner);isp_release_retired(owner);}
  pthread_mutex_unlock(&isp_guard);pthread_mutex_unlock((void*)((uint8_t*)context+0x10));return result;
 }
 const uint8_t *private=*(const uint8_t**)((const uint8_t*)context+0x312c),*chromatix=*(const uint8_t**)((const uint8_t*)context+0x1c);
 const void *private_event=(const void*)(uintptr_t)isp_word(event,20);
 const void *output=private_event?(const void*)(uintptr_t)isp_word(private_event,4):NULL;
 if(output)program_frame=isp_word(output,0x1c);
 if(owner&&private&&owner->private_state==private&&owner->attempts++<32){
  diagnostic_available=1;diagnostic[0]=owner->identity;diagnostic[1]=isp_word(event,4);
  diagnostic[2]=pending;diagnostic[3]=isp_word(context,0x48);diagnostic[4]=isp_word(context,0x50);diagnostic[5]=isp_word(context,0x5c);
  diagnostic[6]=!memcmp(private,private+0x1c,28);diagnostic[7]=isp_word(private,0x60);diagnostic[8]=isp_word(event,12);diagnostic[9]=program_frame;
 }
 if(owner&&private&&chromatix&&owner->private_state==private&&owner->chromatix==chromatix&&isp_profile(owner->fingerprint)>=0&&
    isp_same_session(owner->identity,isp_word(event,4))&&isp_word(context,0xc)&&isp_word(context,0x50)==1&&isp_word(context,0x5c)==1&&isp_word(context,0x48)==0&&
    !memcmp(private,private+0x1c,28)){
  uint64_t now=isp_now();if(pending==1)owner->last_submit_us=now;
  if(owner->last_submit_us){
   p.version=1;p.size=sizeof(p);p.profile=(uint32_t)isp_profile(owner->fingerprint);p.identity=isp_word(event,4);p.mct_word12=isp_word(event,12);p.flags=TALKMAN_ISP_QUEUE_MATCH|TALKMAN_ISP_DIAGNOSTIC_ONLY|TALKMAN_ISP_FRAME_UNBOUND|(pending==1?TALKMAN_ISP_QUEUE_NEW:0);
   p.sequence=++owner->sequence;p.generation=owner->generation;p.observed_us=now;p.last_submit_us=owner->last_submit_us;p.requested_bits=requested;p.effective_bits=isp_word(private,0x60);p.residual_bits=isp_word(private,0x6c);p.factory_bits=isp_word(chromatix,0x7e28);
   memcpy(p.balance_bits,chromatix+0x48,16);memcpy(p.applied_bits,private+0x40,16);memcpy(p.registers,private+0x1c,28);
   if(isp_packet_valid(&p)){owner->latest=p;valid=1;report=owner->reports++;}
  }
 }
 if(!valid)isp_invalidate(owner);
 pthread_mutex_unlock(&isp_guard);pthread_mutex_unlock((void*)((uint8_t*)context+0x10));
 if(diagnostic_available)ISPLOG("ISP_EVENT streamIdentity=%08x eventIdentity=%08x pendingBefore=%u pendingAfter=%u enabled=%u triggerEnabled=%u commandsEqual=%u effective=%08x mct_word12=%u outputFrame=%u physical_frame_bound=false",diagnostic[0],diagnostic[1],diagnostic[2],diagnostic[3],diagnostic[4],diagnostic[5],diagnostic[6],diagnostic[7],diagnostic[8],diagnostic[9]);
 if(valid&&report<32)ISPLOG("ISP_PROGRAM profile=%u identity=%08x generation=%u sequence=%u mct_word12=%u outputFrame=%u observedUs=%llu submitUs=%llu flags=%u requested=%08x effective=%08x residual=%08x factory=%08x balance=%08x/%08x/%08x/%08x applied=%08x/%08x/%08x/%08x regs=%08x/%08x/%08x/%08x/%08x/%08x/%08x physical_frame_bound=false",p.profile,p.identity,p.generation,p.sequence,p.mct_word12,program_frame,(unsigned long long)p.observed_us,(unsigned long long)p.last_submit_us,p.flags,p.requested_bits,p.effective_bits,p.residual_bits,p.factory_bits,p.balance_bits[0],p.balance_bits[1],p.balance_bits[2],p.balance_bits[3],p.applied_bits[0],p.applied_bits[1],p.applied_bits[2],p.applied_bits[3],p.registers[0],p.registers[1],p.registers[2],p.registers[3],p.registers[4],p.registers[5],p.registers[6]);
 return result;
}
__attribute__((visibility("default")))
int talkman_isp_streamoff(void *module,void *context,void *event,isp_three_fn original){
 uint32_t generation=isp_lifecycle_begin(context);int result=original(module,context,event);if(context){pthread_mutex_lock((void*)((uint8_t*)context+0x10));pthread_mutex_lock(&isp_guard);struct isp_owner *owner=isp_find(context);if(owner&&isp_word(context,0xc)==0){owner->retiring=1;isp_invalidate(owner);}pthread_mutex_unlock(&isp_guard);pthread_mutex_unlock((void*)((uint8_t*)context+0x10));}isp_lifecycle_end(context,generation,result);return result;
}
__attribute__((visibility("default")))
void talkman_isp_destroy(void *module,void *context,isp_done_fn original){
 uint32_t generation=isp_lifecycle_begin(context);pthread_mutex_lock(&isp_guard);struct isp_owner *owner=isp_find(context);if(owner){owner->retiring=1;isp_invalidate(owner);}pthread_mutex_unlock(&isp_guard);original(module,context);isp_lifecycle_end(context,generation,1);
}
__attribute__((visibility("default")))
int talkman_isp_program_latest_v1(unsigned profile,uint32_t identity,uint64_t after,uint64_t now,struct talkman_isp_program_snapshot *out){
 if(!out)return 1;memset(out,0,sizeof(*out));if(!isp_enabled()||profile>1||!identity||now<after)return 1;int found=0;
 pthread_mutex_lock(&isp_guard);if(isp_poisoned){pthread_mutex_unlock(&isp_guard);return 2;}for(unsigned i=0;i<8;i++){
  if(isp_owners[i].inflight||isp_owners[i].lifecycle_active||isp_owners[i].retiring)continue;
  const struct talkman_isp_program_snapshot *p=&isp_owners[i].latest;
  if(p->version!=1||p->size!=sizeof(*p)||p->profile!=profile||p->identity!=identity||
     (p->flags&13u)!=13u||(p->flags&~15u)||p->reserved||!p->generation||!p->sequence||
     !p->last_submit_us||p->last_submit_us>p->observed_us||
     p->observed_us<after||p->observed_us>now||now-p->observed_us>250000u||!isp_packet_valid(p))continue;
  if(found){found=2;break;}*out=*p;found=1;
 }pthread_mutex_unlock(&isp_guard);if(found!=1){memset(out,0,sizeof(*out));return 2;}return 0;
}
