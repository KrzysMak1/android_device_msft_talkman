#define _GNU_SOURCE
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <dlfcn.h>
#include <pthread.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/time.h>
#include <sys/system_properties.h>
#include "../windows_aec/start_policy.h"
#include <android/log.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include "awb_protocol.h"
#include "../talkman_3a_io.h"
#include "wb_cap.h"
#include "flash_awb.h"
#include "completed_awb.h"
#include "applied_wb.h"
#include "startup_wb.h"
#include "../windows_aec/front_start.h"
#include "../windows_aec/frame_limit.h"
#include "../windows_aec/rear_start.h"
#include "../windows_lsc/lsc_live_pair.h"
#include "../windows_gamma/gamma_snapshot.h"
#include "../windows_gamma/gamma_live_ev.h"
#include <sys/uio.h>
#include <sys/mman.h>
#include "../windows_arc/talkman_3a_live.h"
#include "../sensors/imx230_long_exposure/gain_snapshot.h"
#include "../sensor_ack/confirmed_program.h"
#include "../windows_aec/physical_timing.h"
#include "../windows_aec/front_face.h"
#include "../windows_aec/tone_diag_gate.h"
#ifndef TALKMAN_AWB_SOCKET_REAR
#define TALKMAN_AWB_SOCKET_REAR "/data/vendor/camera/windows-awb-rear.sock"
#endif
#ifndef TALKMAN_AWB_SOCKET_FRONT
#define TALKMAN_AWB_SOCKET_FRONT "/data/vendor/camera/windows-awb-front.sock"
#endif
#define LOG(...) __android_log_print(4,"TalkmanWindowsAWB",__VA_ARGS__)
typedef int (*event_fn)(void *,void *);
typedef int (*init_fn)(void *,void *);
typedef void (*done_fn)(void *);
struct applied_entry {struct talkman_awb_reply value;struct talkman_awb_compact_reply full;uint64_t time,source_us,epoch,ae_generation;uint32_t lsc_gain_q8;};
typedef int (*kelvin_fn)(void *,float *,float *,float *,float);
static int kelvin_callback(void *,float *,float *,float *,float);
static int kelvin_full_query(int,const struct talkman_awb_request *,struct talkman_awb_reply *);
#include "camera_cpu.h"
struct awb_port {
 struct talkman_cpu_port cpu;
 int win_video;
 struct talkman_cpu_port streams,encoders;
 void *port,*awb_object;kelvin_fn *kelvin_slot;int profile,active;uint32_t session,sequence,last_frame,lines;
 uint64_t start,aec_time,result_time,applied_time,lock_applied_time;float seconds,requested_gain;
 int queued_flash,flash_window,flash_result;
 int flash,wb_mode,locked,hold_valid,ae_manual;uint32_t kelvin;
 uint64_t ae_generation,queued_ae_generation;
 struct talkman_awb_reply result,applied,hold;struct talkman_awb_compact_reply result_full;unsigned reports,controls,applications,unavailable,timing_reports;
 struct applied_entry history[32];unsigned history_cursor,history_count;
 uint64_t epoch,queued_time;int pending;struct talkman_awb_request queued;
 struct talkman_aec_timing queued_timing;
 struct talkman_gain_snapshot queued_gain;
 struct talkman_exposure_program queued_program;
 struct talkman_exposure_program result_program;
 uint32_t result_valid_us,result_lsc_gain_q8;
 struct talkman_gamma_reply gamma;uint64_t gamma_time;uint32_t gamma_generation,queued_gamma_generation;int queued_gamma;unsigned gamma_reports;
 unsigned ae_control_count;uint32_t ae_control_seen[128];
 /* Mode/Kelvin switch: last actually forwarded original output, bounded. */
 struct talkman_awb_reply transition;uint64_t transition_time;
 unsigned startup_wb_reports;
 int startup_wb;
 uint64_t startup_wb_first_stats;
};
static struct awb_port ports[8];static event_fn native_event;
static pthread_mutex_t guard=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ready=PTHREAD_COND_INITIALIZER;
static pthread_once_t thread_once=PTHREAD_ONCE_INIT;
static uint64_t next_epoch;
static int thread_ready;
/* The MCT delivery thread must never wait for a math socket. Only the latest
 * copied real frame per port is queued. A separate thread owns all sockets;
 * session epochs invalidate in-flight replies before ports are reused. */
static uint32_t word(const void *p,unsigned off){uint32_t v;memcpy(&v,(const uint8_t *)p+off,4);return v;}
/* R02: publish the forwarded complete original result + gamma for the ARC
 * still path (talkman_3a_live.h). Best effort, never blocks MCT delivery. */
static void publish_3a_live(int profile,const struct talkman_awb_reply *r,const struct talkman_awb_compact_reply *full,
 const struct talkman_gamma_reply *gamma,int gamma_ok,uint64_t now,uint64_t source_us){
 static uint8_t *map;static int failed;
 if(profile<0||profile>1||!full||full->magic!=TALKMAN_AWB_COMPACT_MAGIC||full->output_bytes!=113||full->status)return;
 struct talkman_3a_live rec={0},*l=&rec;
 l->magic=TALKMAN_3A_LIVE_MAGIC;l->version=1;l->profile=(uint32_t)profile;l->frame=r->frame;l->sequence=r->sequence;
 l->cct=word(r->original_output,24);for(unsigned c=0;c<3;++c)l->gains_q8[c]=word(r->original_output,44+c*4);
 l->time_us=now;memcpy(l->compact,full->original_output,113);
 gamma_ok=gamma_ok&&gamma&&gamma->frame==r->frame&&gamma->sequence==r->sequence;
 l->gamma_valid=gamma_ok?1u:0u;if(gamma_ok)memcpy(l->gamma,gamma->byte_curve,256);
 /* NOT 1:1 with Windows. File-only sequence and unused bytes stay local. */
 if(fb_publish(profile,FB_AWB,r->frame,0,source_us,l,sizeof(*l))||failed)return;
 if(!map){
  int fd=open(TALKMAN_3A_LIVE_PATH,O_RDWR|O_CREAT|O_CLOEXEC,0640);if(fd<0){failed=1;return;}
  if(ftruncate(fd,1024)){close(fd);failed=1;return;}
  void *m=mmap(NULL,1024,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);close(fd);if(m==MAP_FAILED){failed=1;return;}map=m;
 }
 l=(struct talkman_3a_live *)(map+512*profile);
 uint32_t seq=__atomic_load_n(&l->seq,__ATOMIC_RELAXED);
 __atomic_store_n(&l->seq,seq|1u,__ATOMIC_RELAXED);__atomic_thread_fence(__ATOMIC_RELEASE);
 memcpy(&l->magic,&rec.magic,offsetof(struct talkman_3a_live,reserved)-sizeof(l->seq));
 l->time_us=rec.time_us;memcpy(l->compact,rec.compact,113);
 if(gamma_ok)memcpy(l->gamma,rec.gamma,256);
 __atomic_thread_fence(__ATOMIC_RELEASE);__atomic_store_n(&l->seq,(seq|1u)+1u,__ATOMIC_RELAXED);
}
static uint64_t now_us(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return(uint64_t)t.tv_sec*1000000u+t.tv_nsec/1000u;}
static int mode(void){char v[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.windowsawb",v);return v[0]>='1'&&v[0]<='2'&&!v[1]?v[0]-'0':0;}
static int windows_mode(int native){
 /* Actual Clark cam_wb_mode_type and the original NIPS preset branches.
  * Custom RGB/OFF, warm fluorescent, twilight/shade and native manual
  * Kelvin retain native handling until their distinct controls are bound. */
 switch(native){case 0:return 0;case 2:return 3;case 3:return 4;case 5:return 1;case 6:return 2;default:return -1;}
}
static int selected_windows_mode(const struct awb_port *s){
 if((s->wb_mode==9||s->wb_mode==10)&&s->kelvin>=2000&&s->kelvin<=10000)return 6;
 return windows_mode(s->wb_mode);
}
/* The pinned native port calls this missing estimate-gains callback with
 * (AWB object,R*,G*,B*,float Kelvin), ARM softfp ABI. A bounded local
 * stateless math query uses the actual module's owner NVM. Never wait with
 * the MCT registry mutex held. This callback runs only on a control change;
 * ordinary per-frame WB remains asynchronous. */
static pthread_mutex_t kelvin_guard=PTHREAD_MUTEX_INITIALIZER;
static int kelvin_fds[2]={-1,-1};static uint32_t kelvin_sequence;
static int kelvin_query(int profile,uint32_t value,struct talkman_kelvin_reply *r){
 int status=1;pthread_mutex_lock(&kelvin_guard);int *fd=kelvin_fds+profile;
 for(unsigned retry=0;retry<2;++retry){
  if(*fd<0){
   *fd=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);if(*fd<0)break;
   struct timeval timeout={0,100000};setsockopt(*fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));setsockopt(*fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout));
   struct sockaddr_un a={.sun_family=AF_UNIX};strcpy(a.sun_path,profile?TALKMAN_AWB_SOCKET_FRONT:TALKMAN_AWB_SOCKET_REAR);
   struct ucred peer;socklen_t length=sizeof(peer);
   if(connect(*fd,(void *)&a,sizeof(a))||getsockopt(*fd,SOL_SOCKET,SO_PEERCRED,&peer,&length)||peer.uid!=1006){close(*fd);*fd=-1;break;}
  }
  struct talkman_kelvin_request q={TALKMAN_KELVIN_MAGIC,1,++kelvin_sequence,value};
  if(send(*fd,&q,sizeof(q),MSG_NOSIGNAL)==sizeof(q)&&recv(*fd,r,sizeof(*r),MSG_TRUNC)==sizeof(*r)&&r->magic==q.magic&&r->sequence==q.sequence&&!r->status&&r->kelvin==value){
   int valid=1;for(unsigned c=0;c<3;++c)if(r->gains_q8[c]<256||r->gains_q8[c]>4096)valid=0;if(valid){status=0;break;}
  }
  close(*fd);*fd=-1;
 }
 pthread_mutex_unlock(&kelvin_guard);return status;
}
static int kelvin_callback(void *object,float *red,float *green,float *blue,float temperature){
 if(!object||!red||!green||!blue||mode()!=1||!(temperature>=2000&&temperature<=10000))return 0;
 uint32_t value=(uint32_t)temperature;if(temperature!=(float)value)return 0;
 int profile=-1;uint64_t epoch=0;unsigned slot=8,matches=0;
 struct talkman_awb_request *frame=malloc(sizeof(*frame));int have_frame=0;
 pthread_mutex_lock(&guard);
 for(unsigned i=0;i<8;++i)if(ports[i].port&&ports[i].awb_object==object&&ports[i].profile>=0&&ports[i].kelvin==value){profile=ports[i].profile;epoch=ports[i].epoch;slot=i;++matches;}
 if(matches==1&&profile<=1&&frame){struct awb_port *s=ports+slot;uint64_t now=now_us();
  if(s->queued.frame&&s->queued_time>=s->start&&now>=s->queued_time&&now-s->queued_time<=250000u&&s->queued_ae_generation==s->ae_generation){
   *frame=s->queued;frame->version=3;frame->sequence=++s->sequence;frame->windows_mode=6;frame->kelvin=value;frame->reserved=0;have_frame=1;}}
 pthread_mutex_unlock(&guard);if(matches!=1||profile>1){free(frame);return 0;}
 struct talkman_kelvin_reply r={0};if(kelvin_query(profile,value,&r)){free(frame);return 0;}
 struct talkman_awb_reply full={0};int full_ready=have_frame&&!kelvin_full_query(profile,frame,&full)&&word(full.original_output,24)==value;
 if(full_ready)for(unsigned c=0;c<3;++c)if(word(full.original_output,44+c*4)!=r.gains_q8[c])full_ready=0;
 free(frame);
 pthread_mutex_lock(&guard);struct awb_port *s=ports+slot;
 int valid=s->port&&s->awb_object==object&&s->epoch==epoch&&s->profile==profile&&s->kelvin==value;
 if(valid){if(full_ready){s->result=full;memset(&s->result_full,0,sizeof(s->result_full));s->result_time=now_us();s->result_valid_us=250000;}*red=(float)r.gains_q8[0]/256.f;*green=(float)r.gains_q8[1]/256.f;*blue=(float)r.gains_q8[2]/256.f;}
 pthread_mutex_unlock(&guard);
 if(valid)LOG("ORIGINAL_KELVIN_CALLBACK profile=%d Kelvin=%u gainsQ8=%u/%u/%u original_code=true owner_NVM=true fullWB=%d sourceFrame=%u",profile,value,r.gains_q8[0],r.gains_q8[1],r.gains_q8[2],full_ready,full.frame);return valid;
}
/* Resolve from the already loaded pinned AF/AEC helper. No new dependency
 * cycle and no original worker wait on this MCT callback. */
static int (*ae_mode)(void);
static int (*ae_gamma)(unsigned,uint64_t,uint32_t *);
static int (*ae_gamma_latest)(unsigned,uint64_t,uint32_t,uint64_t,struct talkman_gamma_snapshot *);
static int gamma_enabled(void){char v[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.wingamma",v);return v[0]=='1'&&!v[1];}
static void (*ae_stream)(unsigned,uint64_t,uint32_t,unsigned);
static void (*ae_manual)(unsigned,uint64_t,int);
static void (*ae_submit)(unsigned,uint64_t,uint32_t,int,int,const struct talkman_exposure_program *,const void *,const void *);
static int (*ae_face_edges)(unsigned,uint64_t,uint32_t,const struct talkman_awb_grid *,uint64_t,uint16_t *);
static pthread_once_t ae_once=PTHREAD_ONCE_INIT;
static void ae_resolve(void){
 void *h=dlopen("/vendor/lib/libtalkman_windows_af.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);if(!h)return;
 ae_face_edges=dlsym(h,"talkman_windows_aec_face_edges_v1");
 ae_gamma_latest=dlsym(h,"talkman_windows_aec_gamma_latest_v1");
 ae_gamma=dlsym(h,"talkman_windows_aec_gamma_state_v1");ae_mode=dlsym(h,"talkman_windows_aec_mode_v1");ae_stream=dlsym(h,"talkman_windows_aec_stream_v1");
 ae_manual=dlsym(h,"talkman_windows_aec_manual_v1");ae_submit=dlsym(h,"talkman_windows_aec_submit_v2");
 dlclose(h);
}
static void disconnect(struct awb_port *s){s->epoch=++next_epoch;s->pending=0;s->history_count=s->history_cursor=0;s->gamma_time=0;s->queued_gamma=0;pthread_cond_signal(&ready);}
static void update_cpu_streams(void){
 unsigned streams=0;
 for(unsigned i=0;i<8;i++)
  streams+=ports[i].cpu.count;
 talkman_cpu_streams(streams);
}
static void clear_stream(struct awb_port *s){if(ae_stream&&s->profile>=0&&s->start)ae_stream(s->profile,s->start,s->session,2);disconnect(s);if(s->flash_window)s->flash=0;s->flash_window=s->flash_result=0;s->active=0;s->aec_time=s->result_time=s->applied_time=0;s->last_frame=0;s->locked=s->hold_valid=s->wb_mode=s->ae_manual=0;s->lock_applied_time=0;s->kelvin=0;s->transition_time=0;s->startup_wb_reports=0;s->startup_wb=0;s->startup_wb_first_stats=0;++s->ae_generation;}
static void ae_control(struct awb_port *s,const void *data){
 /* Actual Clark MCT/Q3A container: AEC op53 is enable, aligned scalar+24.
  * Recorded public Camera2 AUTO/OFF/AUTO transitions on both cameras prove
  * 1/0/1. Op94 is HAL version3, not AE mode. Never infer this from an app. */
 if(word(data,0)||word(data,8)||word(data,16)!=53)return;
 uint32_t value=word(data,24);if(value>1)return;
 int manual=!value;if(s->ae_manual==manual)return;
 s->ae_manual=manual;if(ae_manual&&s->profile>=0)ae_manual(s->profile,s->start,manual);++s->ae_generation;s->pending=0;s->result_time=0;
 s->reports=s->applications=s->timing_reports=s->unavailable=0;
 LOG("ORIGINAL_AWB_AE_CONTROL profile=%d manual=%d generation=%llu",s->profile,manual,(unsigned long long)s->ae_generation);
}
/* Only a current-session, exact-byte completed write may supply original
 * AE/WB inputs. The bounded producer history handles queued sensor updates.
 * Missing binding retains the native pipeline; no fabricated ACK/frame tag. */
static int snapshot(int front,uint64_t start,uint64_t now,struct talkman_gain_snapshot *out,
 struct talkman_exposure_program *program,uint32_t stats_frame,uint32_t session){
 memset(out,0,sizeof(*out));memset(program,0,sizeof(*program));if(front<0||front>1||!start||now<start)return 1;
 void *observer=dlopen("/vendor/lib/libtalkman_sensor_ack.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);if(!observer)return 1;
 int(*get_ack)(unsigned,uint64_t,uint64_t,struct talkman_sensor_ack_registers *)=dlsym(observer,"talkman_sensor_ack_registers_v2");
 struct talkman_sensor_ack_registers ack;int missing=!get_ack||get_ack(front,start,now,&ack);dlclose(observer);if(missing)return 1;
 void *h=dlopen(front?"/vendor/lib/libmmcamera_ducati.so":"/vendor/lib/libmmcamera_mot_imx230_longexp.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);if(!h)return 1;
 int(*get)(unsigned,struct talkman_exposure_program_v3 *)=dlsym(h,front?"talkman_ducati_exposure_program_v3":"talkman_sensor_exposure_program_v3");
 struct talkman_exposure_program_v3 candidate;unsigned index;int status=1;
 for(index=0;get&&index<TALKMAN_PROGRAM_HISTORY_COUNT;index++){
  if(get(index,&candidate))break;
  if(!talkman_program_confirmed(front,start,now,&candidate,&ack)){*program=candidate.program;*out=program->gain;status=0;break;}
 }
 dlclose(h);
 if(!status&&stats_frame&&tone_diag_enabled())
  LOG("WIN_TONE_STATS_JOIN profile=%d session=%08x statsFrame=%u observedUs=%llu programUs=%llu ackGen=%u ackSeq=%u ackUs=%llu regsFNV=%08x physical_frame_bound=false",
      front,session,stats_frame,(unsigned long long)now,(unsigned long long)out->monotonic_us,
      ack.ack.generation,ack.ack.sequence,(unsigned long long)ack.ack.monotonic_us,ack.ack.register_fnv);
 if(!status){
  static unsigned reports[2];static uint32_t generations[2];if(generations[front]!=ack.ack.generation){generations[front]=ack.ack.generation;reports[front]=0;}char value[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.ackdiag",value);
  if(!strcmp(value,"1")&&reports[front]++<24)LOG("EXACT_SENSOR_PROGRAM profile=%d generation=%u sequence=%u regs=%u history=%u programUs=%llu kernelWriteUs=%llu source=full-register-byte-match applied_frame=false",front,ack.ack.generation,ack.ack.sequence,ack.ack.register_count,index,(unsigned long long)out->monotonic_us,(unsigned long long)ack.ack.monotonic_us);
 }
 return status;
}
static int physical_timing(unsigned profile,uint64_t start,uint64_t now,unsigned lines,int manual,
 struct talkman_aec_timing *out){
 void *h=dlopen("/vendor/lib/libtalkman_windows_af.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);
 if(!h)return 1;
 int status=2;
 if(manual){int(*get)(unsigned,uint64_t,uint64_t,struct talkman_aec_timing *)=dlsym(h,"talkman_aec_mode_v1");if(get)status=get(profile,start,now,out);}
 else{int(*get)(unsigned,uint64_t,uint64_t,unsigned,struct talkman_aec_timing *)=dlsym(h,"talkman_aec_timing_v1");if(get)status=get(profile,start,now,lines,out);}
 dlclose(h);return status;
}
/* Keep the Android donor's ordinary AWB publication in the uncapped
 * raw+44/48/52 domain. The atomic sRGB path consumes capped raw+0/4/8
 * together with the corresponding full CCM (Windows Run3A: 0x452100). */
static uint32_t srgb_awb_cap_q8(void){
 return talkman_wb_cap(0);
}
static int flash_enabled(void){
 char value[PROP_VALUE_MAX]={0};
 return __system_property_get(FLASH_AWB_PROP,value)==1&&value[0]=='1'&&
        __system_property_get("persist.vendor.camera.talkman.re16.hillflash",value)==1&&value[0]=='1';
}
static int hill_read(const char *path,char *buf,size_t size){
 int fd=open(path,O_RDONLY|O_CLOEXEC);
 if(fd<0)return 0;
 ssize_t n=read(fd,buf,size-1);
 close(fd);
 if(n<=0||(size_t)n>=size-1)return 0;
 buf[n]=0;return 1;
}
struct flash_baseline {
 struct hill_event event;
 uint64_t time,epoch,generation;
 uint32_t frame;
};
static int hill_status(struct hill_event *event){
 char buf[512];
 return hill_read(HILL_ROOT "status",buf,sizeof(buf))&&hill_parse(buf,event);
}
/* Math thread only. No sysfs I/O in MCT or under guard. Keep waiting for
 * fired to advance during LED estimation, then consume the reference once. */
static int flash_request(struct flash_baseline *ref,struct talkman_awb_request *q,
                         uint64_t epoch,uint64_t generation,uint64_t received){
 struct hill_event before,after;
 char mix[32];
 if(!ref->frame||ref->epoch!=epoch||ref->generation!=generation||
    received<ref->time||received-ref->time>FLASH_REF_US||!hill_status(&before))return 0;
 if(!hill_new(&ref->event,&before))return 0;
 uint32_t frame=ref->frame;
 ref->frame=0;
 if(!hill_read(HILL_ROOT "mix",mix,sizeof(mix))||!hill_status(&after)||
    !hill_new(&ref->event,&after)||before.row!=after.row||!flash_pack(q,frame,mix))return 0;
 LOG("RE16_FLASH_AWB_INPUT frame=%u ref=%u fired=%u row=%d mix=%u/%u",q->frame,
     frame,after.fired,after.row,q->kelvin&255,q->kelvin>>8);
 return 1;
}
static int enqueue(struct awb_port *s,const void *header,uint64_t now){
 if(!__atomic_load_n(&thread_ready,__ATOMIC_ACQUIRE))return 12;
 int wb=selected_windows_mode(s);
 uint32_t gamma_generation=0;int want_gamma=!talkman_gamma_live_ev_enabled()&&gamma_enabled()&&ae_gamma&&s->profile>=0&&!ae_gamma(s->profile,s->start,&gamma_generation);
 if(s->flash){
  if(!s->flash_window||!flash_allowed(flash_enabled(),s->profile,wb,s->locked,s->ae_manual))return 1;
  want_gamma=0;
 }
 if(s->profile<0||!s->active||((wb<0||s->locked)&&!want_gamma))return 1;
 struct talkman_gain_snapshot gain;struct talkman_exposure_program program;
 if(snapshot(s->profile,s->start,now,&gain,&program,0,0)||gain.version!=1||gain.reserved||!gain.lines||gain.monotonic_us<s->start||gain.monotonic_us>now)return 2;
 uint32_t exposure_us=0;
 if(!s->ae_manual){
  if(!s->aec_time||now<s->aec_time||now-s->aec_time>250000u)return 1;
  if(gain.lines!=s->lines)return 2;
  if(!(s->seconds>0&&s->seconds<=32)||!(s->requested_gain>=1&&s->requested_gain<=256))return 3;
  exposure_us=(uint32_t)((double)s->seconds*1000000.+.5);
 }
 uint32_t frame=word(header,8);if(!frame||(s->last_frame&&(int32_t)(frame-s->last_frame)<=0))return 4;
 const uint8_t *bg=(const void *)(uintptr_t)word(header,0xa0),*hist=(const void *)(uintptr_t)word(header,0xdc);
 if(!bg||!hist||word(bg,0x3cc24))return 5;
 struct talkman_awb_request q={.magic=TALKMAN_AWB_MAGIC,.version=wb==6?3:TALKMAN_AWB_VERSION,.sequence=++s->sequence,.frame=frame,
  .exposure_us=exposure_us,.analog_q8=gain.analog_q8,.digital_q8=gain.digital_q8,
  .preview_control=1,.gain_cap_q8=srgb_awb_cap_q8(),.windows_mode=wb<0?0u:(uint32_t)wb,.kelvin=wb==6?s->kelvin:0};
 struct talkman_aec_timing timing={0};uint32_t actual_us=0;
 if(s->ae_manual){
  if(physical_timing(s->profile,s->start,now,gain.lines,1,&timing))return 13;
  int detailed=program.version==2;
  if(detailed?talkman_register_program_exposure(&timing,s->profile,s->start,now,&program,&actual_us):
     talkman_program_exposure(&timing,s->profile,s->start,now,gain.lines,&actual_us))return 13;
  q.exposure_us=actual_us;
  /* Diagnostic footer version2 explicitly identifies a manual sensor PROGRAM,
   * not correspondence with the dormant native automatic AEC target. */
  timing.version=detailed?4:2;timing.lines=gain.lines;timing.reserved=1;
  if(s->timing_reports++<12)LOG("ORIGINAL_AWB_MANUAL_EXPOSURE profile=%d frame=%u exposureUs=%u lines=%u lineLength=%u vtClock=%u analogQ8=%u digitalQ8=%u source=live-native-mode-and-current-session-sensor-program applied_frame=false",s->profile,frame,actual_us,gain.lines,timing.line_length,timing.vt_clock,gain.analog_q8,gain.digital_q8);
  if(detailed&&s->timing_reports<=12)LOG("ORIGINAL_AWB_REGISTER_INTEGRATION frame=%u requestedLines=%u coarseLines=%u shift=%u effectiveLines=%u programFLL=%u",frame,gain.lines,program.coarse_lines,program.integration_shift,program.coarse_lines<<program.integration_shift,program.frame_length);
 }else if(!physical_timing(s->profile,s->start,now,gain.lines,0,&timing)&&
    !talkman_timing_exposure(&timing,s->profile,s->start,now,gain.lines,&actual_us)){
  if(s->timing_reports++<8)LOG("ORIGINAL_AWB_PHYSICAL_EXPOSURE profile=%d frame=%u exposureUs=%u nativeUs=%u lines=%u lineLength=%u vtClock=%u source=matching-native-mode-and-register-program applied_frame=false",s->profile,frame,actual_us,q.exposure_us,gain.lines,timing.line_length,timing.vt_clock);
  q.exposure_us=actual_us;
 }
 memcpy(&q.grid,bg,sizeof(q.grid));for(unsigned c=0;c<4;++c)memcpy(q.histogram[c],hist+c*0x4000,1024);
 uint16_t face_edges[4];
 if(!s->flash&&wb==0&&!s->locked&&!s->ae_manual&&ae_face_edges&&
    ae_face_edges(s->profile,s->start,s->session,&q.grid,now,face_edges))
  talkman_awb_face_set(&q,face_edges);
 if(s->startup_wb&&!s->startup_wb_first_stats&&!q.windows_mode&&!s->ae_manual)
  s->startup_wb_first_stats=now;
 s->queued_flash=s->flash;
 s->queued_gamma=want_gamma;s->queued_gamma_generation=gamma_generation;s->queued=q;s->queued_timing=timing;s->queued_gain=gain;s->queued_program=program;s->queued_ae_generation=s->ae_generation;s->queued_time=now;s->pending=1;s->last_frame=frame;pthread_cond_signal(&ready);return 0;
}
/* Explicit, bounded diagnostic capture on the existing math thread. No disk
 * I/O on MCT. Version2 property is distinct from native AEC boundary capture.
 * These are genuine live requests, not synthetic capability fixtures. */
static void capture_request(int profile,const struct talkman_awb_request *q,
 const struct talkman_aec_timing *t,const struct talkman_gain_snapshot *gain,
 uint64_t start,uint64_t received,const struct talkman_exposure_program *program){
 static unsigned counts[2];struct manual_key {uint32_t e,ag,dg,mode,n;};static struct manual_key keys[2][8];
 char value[PROP_VALUE_MAX]={0};if(profile<0||profile>1||!t->version)return;
 __system_property_get("persist.camera.talkman.aecprobe",value);if(value[1])return;
 unsigned id=0;
 if(value[0]=='2'){if(counts[profile]>=4)return;id=++counts[profile];}
 else if((value[0]=='4'||value[0]=='5')&&(t->version==2||t->version==4)&&t->reserved==1){
  if(value[0]=='5'&&q->exposure_us<500000u)return;
  struct manual_key *key=NULL;for(unsigned i=0;i<8;++i){struct manual_key *k=keys[profile]+i;
   if(!k->n){*k=(struct manual_key){q->exposure_us,q->analog_q8,q->digital_q8,q->windows_mode,0};key=k;break;}
   if(k->e==q->exposure_us&&k->ag==q->analog_q8&&k->dg==q->digital_q8&&k->mode==q->windows_mode){key=k;break;}}
  if(!key||key->n>=2)return;++key->n;id=++counts[profile];
 }else return;
 char path[180];snprintf(path,sizeof(path),"/data/vendor/camera/aec-physical-camera%d-frame%u-%u-pid%d.bin",profile,q->frame,id,getpid());
 int fd=open(path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);if(fd<0)return;
 const uint8_t *data=(const void *)q;size_t left=sizeof(*q);int ok=1;
 while(left){ssize_t n=write(fd,data,left);if(n<0&&errno==EINTR)continue;if(n<=0){ok=0;break;}data+=n;left-=n;}
 if(ok&&write(fd,t,sizeof(*t))!=sizeof(*t))ok=0;
 if(ok&&(t->version==2||t->version==4)){uint64_t times[2]={start,received};if(write(fd,gain,sizeof(*gain))!=sizeof(*gain)||write(fd,times,sizeof(times))!=sizeof(times))ok=0;}
 if(ok&&t->version==4&&write(fd,program,sizeof(*program))!=sizeof(*program))ok=0;
 close(fd);
 LOG("ORIGINAL_AEC_PHYSICAL_REQUEST profile=%d frame=%u complete=%d file=%s",profile,q->frame,ok,path);
}
/* NOT 1:1 with Windows. AWB and standalone gamma each own their socket and slot. */
struct connection {int fd;uint64_t epoch;uint32_t gamma_generation,serial,gamma_index,awb_index;struct talkman_shm channel;};
static void close_math(struct connection *c){talkman_3a_close(&c->channel,&c->fd);}
/* Opt-in, bounded solver evidence on THIS math thread, never on MCT. These
 * are normalized real inputs plus the full original reply, not saved images.
 * A new socket has independent temporal state; query_index1 proves its start.
 * Mid-session capture is explicitly distinguishable and cannot be replayed as
 * a fresh original sequence. At most160 records/profile/process/token. */
static void capture_gamma(int profile,const struct connection *c,const struct talkman_gamma_reply *r){
 static char token[PROP_VALUE_MAX];static unsigned count[2];char value[PROP_VALUE_MAX]={0};
 __system_property_get("persist.camera.talkman.gammacap",value);size_t n=strlen(value);
 if(profile<0||profile>1||!n||n>16||!strcmp(value,"0"))return;
 for(size_t i=0;i<n;i++)if(!((value[i]>='a'&&value[i]<='z')||(value[i]>='A'&&value[i]<='Z')||(value[i]>='0'&&value[i]<='9')||value[i]=='_'||value[i]=='-'))return;
 if(strcmp(token,value)){strcpy(token,value);count[0]=count[1]=0;}
 if(count[profile]>=160)return;unsigned index=++count[profile];
 char path[180];snprintf(path,sizeof(path),"/data/vendor/camera/gamma-solver-%s-cam%d-%u-pid%d.bin",value,profile,index,getpid());
 int fd=open(path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);if(fd<0)return;
 uint32_t header[10]={0x31434757,1,(uint32_t)profile,sizeof(*r),(uint32_t)c->epoch,(uint32_t)(c->epoch>>32),c->gamma_generation,c->serial,c->gamma_index,0};
 int ok=write(fd,header,sizeof(header))==sizeof(header)&&write(fd,r,sizeof(*r))==sizeof(*r);close(fd);
 LOG("ORIGINAL_GAMMA_CAPTURE profile=%d frame=%u complete=%d file=%s",profile,r->frame,ok,path);
}
static int connect_math(struct connection *c,int profile,int streaming){
 if(c->fd<0){
  int rc=talkman_3a_connect(&c->channel,&c->fd,profile?TALKMAN_AWB_SOCKET_FRONT:TALKMAN_AWB_SOCKET_REAR,streaming);
  if(rc)return rc+5;
  ++c->serial;c->gamma_index=c->awb_index=0;
 }
 return 0;
}
/* Keep the queued statistics immutable when overriding the first wire word. */
static int send_statistics(struct connection *c,const struct talkman_awb_request *q,uint32_t magic){
 if(magic==TALKMAN_AWB_MAGIC)return talkman_3a_send(&c->channel,c->fd,q->sequence,q,sizeof(*q),NULL,0);
 return talkman_3a_send(&c->channel,c->fd,q->sequence,&magic,4,(const uint8_t *)q+4,sizeof(*q)-4);
}
static int calculate(struct connection *c,int profile,const struct talkman_awb_request *q,struct talkman_awb_reply *r,struct talkman_awb_compact_reply *full){
 /* Only the one-shot Kelvin callback requests the short reply. */
 int connected=connect_math(c,profile,full!=NULL);if(connected)return connected;
 if(full){
  memset(full,0,sizeof(*full));uint32_t magic=TALKMAN_AWB_FULL_REQUEST_MAGIC;
  if(send_statistics(c,q,magic)||recv(c->fd,full,sizeof(*full),MSG_TRUNC)!=sizeof(*full)||
     full->magic!=TALKMAN_AWB_COMPACT_MAGIC||full->version!=1||full->sequence!=q->sequence||full->frame!=q->frame||full->status||full->profile!=(unsigned)profile||full->output_bytes!=113||full->original_output[112]>1||full->padding[0]||full->padding[1]||full->padding[2]||
     (c->channel.slot&&talkman_shm_complete(&c->channel,full->sequence))){
   close_math(c);return 8;
  }
  *r=(struct talkman_awb_reply){.magic=q->magic,.sequence=q->sequence,.frame=q->frame,.grid_fnv=full->grid_fnv};memcpy(r->original_output,full->original_output,112);
 }else if(send_statistics(c,q,TALKMAN_AWB_MAGIC)||recv(c->fd,r,sizeof(*r),MSG_TRUNC)!=sizeof(*r)||
    r->magic!=q->magic||r->sequence!=q->sequence||r->frame!=q->frame||r->status||
    (c->channel.slot&&talkman_shm_complete(&c->channel,r->sequence))){close_math(c);return 8;}
 ++c->awb_index;
 /* Preserve the legacy uncapped target check except for the verified ISP range. */
 unsigned cct=word(r->original_output,24);
 const unsigned max_target=q->gain_cap_q8==TALKMAN_WB_MSM8992_Q8?q->gain_cap_q8:4096u;
 for(unsigned i=0;i<3;++i){
  unsigned g=word(r->original_output,44+i*4);
  if(g<256||g>max_target)return 9;
 }
 return cct<1500||cct>25000?10:0;
}
/* Bounded opt-in provenance for the future full3A/ARC consumer. Always on
 * the existing math thread, after publication and outside the MCT mutex.
 * Default unset performs no extra query, file I/O or calibration change. */
static int completed_write_all(int fd,const void *source,size_t size){
 const uint8_t *p=source;while(size){ssize_t n=write(fd,p,size);if(n<0&&errno==EINTR)continue;if(n<=0)return 1;p+=n;size-=n;}return 0;
}
static void capture_completed_awb(struct connection *c,int profile,const struct talkman_awb_request *q,
 const struct talkman_awb_reply *r,const struct talkman_awb_compact_reply *companion,uint64_t start,uint64_t received,uint64_t completed,uint64_t epoch){
 static char token[PROP_VALUE_MAX];static unsigned count[2];char value[PROP_VALUE_MAX]={0};
 __system_property_get("persist.camera.talkman.fullwbcap",value);size_t length=strlen(value);
 if(profile<0||profile>1||!length||length>16||!strcmp(value,"0")||c->fd<0)return;
 for(size_t i=0;i<length;i++)if(!((value[i]>='a'&&value[i]<='z')||(value[i]>='A'&&value[i]<='Z')||(value[i]>='0'&&value[i]<='9')||value[i]=='_'||value[i]=='-'))return;
 if(strcmp(token,value)){strcpy(token,value);count[0]=count[1]=0;}if(count[profile]>=4)return;
 if(!companion||companion->status||companion->output_bytes!=113||companion->frame!=q->frame||companion->sequence!=q->sequence||memcmp(companion->original_output,r->original_output,112))return;
 struct talkman_awb_compact_reply full=*companion;
 unsigned index=++count[profile];char path[180];snprintf(path,sizeof(path),"/data/vendor/camera/full-wb-%s-cam%d-%u-pid%d.bin",value,profile,index,getpid());
 int fd=open(path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);if(fd<0)return;
 uint32_t header[12]={0x31574246,1,(uint32_t)profile,sizeof(*q),sizeof(*r),sizeof(full),c->serial,c->awb_index,(uint32_t)epoch,(uint32_t)(epoch>>32),0,0};
 uint64_t times[4]={start,received,completed,now_us()};
 int ok=!completed_write_all(fd,header,sizeof(header))&&!completed_write_all(fd,times,sizeof(times))&&
  !completed_write_all(fd,q,sizeof(*q))&&!completed_write_all(fd,r,sizeof(*r))&&!completed_write_all(fd,&full,sizeof(full));close(fd);
 LOG("ORIGINAL_COMPLETED_WB_CAPTURE profile=%d frame=%u sequence=%u serial=%u queryIndex=%u bytes=113 realSkip=%u complete=%d file=%s applied_frame=false",profile,q->frame,q->sequence,c->serial,c->awb_index,full.original_output[112],ok,path);
}
static int calculate_gamma(struct connection *c,int profile,const struct talkman_awb_request *q,struct talkman_gamma_reply *r){
 int connected=connect_math(c,profile,1);if(connected)return connected;
 uint32_t magic=TALKMAN_GAMMA_MAGIC;
 if(send_statistics(c,q,magic)||recv(c->fd,r,sizeof(*r),MSG_TRUNC)!=sizeof(*r)||
    r->magic!=magic||r->version!=1||r->sequence!=q->sequence||r->frame!=q->frame||r->status||
    r->analog_q8!=q->analog_q8||r->digital_q8!=q->digital_q8||r->normalized_flag>1||r->temporal_control||r->exposure_adjustment!=0||
    (c->channel.slot&&talkman_shm_complete(&c->channel,r->sequence))){close_math(c);return 8;}
 for(unsigned i=0;i<256;i++){
  if((i&&r->byte_curve[i]<r->byte_curve[i-1])||(!i&&r->byte_curve[i])){close_math(c);return 9;}
  for(unsigned channel=0;channel<3;channel++)if(r->rgb_vfe[channel*256+i]!=((uint32_t)r->byte_curve[i]*257u>>4)){close_math(c);return 9;}
 }
 ++c->gamma_index;capture_gamma(profile,c,r);
 return 0;
}
static int kelvin_full_query(int profile,const struct talkman_awb_request *q,struct talkman_awb_reply *r){
 struct connection c={.fd=-1};int status=calculate(&c,profile,q,r,NULL);close_math(&c);return status;
}
static void *math_loop(void *unused){
 (void)unused;struct connection connections[8],gammas[8];for(unsigned i=0;i<8;++i){connections[i]=(struct connection){.fd=-1};gammas[i]=(struct connection){.fd=-1};}
 struct flash_baseline ambient[8]={0};
 unsigned cursor=0;
 for(;;){
  struct talkman_awb_request q;struct talkman_aec_timing timing={0};struct talkman_gain_snapshot gain={0};struct talkman_exposure_program program={0};uint64_t epoch=0,ae_generation=0,start=0,received=0;int flash=0,profile=-1,do_wb=0,do_gamma=0;uint32_t gamma_generation=0;unsigned slot=8;
  pthread_mutex_lock(&guard);
  for(;;){
   for(unsigned i=0;i<8;++i)if(connections[i].epoch!=ports[i].epoch){close_math(connections+i);connections[i].epoch=ports[i].epoch;}
   for(unsigned i=0;i<8;++i)if(gammas[i].epoch!=ports[i].epoch){close_math(gammas+i);gammas[i].epoch=ports[i].epoch;}
   for(unsigned n=0;n<8;++n){unsigned i=(cursor+n)%8;struct awb_port *s=ports+i;
    if(s->port&&s->pending){flash=s->queued_flash;do_wb=!s->locked&&selected_windows_mode(s)>=0;do_gamma=s->queued_gamma;gamma_generation=s->queued_gamma_generation;q=s->queued;timing=s->queued_timing;gain=s->queued_gain;program=s->queued_program;start=s->start;ae_generation=s->queued_ae_generation;s->pending=0;epoch=s->epoch;received=s->queued_time;profile=s->profile;slot=i;cursor=(i+1)%8;break;}}
   if(slot<8)break;
   pthread_cond_wait(&ready,&guard);
  }
  pthread_mutex_unlock(&guard);
  struct flash_baseline *ref=ambient+slot;
  if(flash&&(!do_wb||!flash_enabled()||!flash_request(ref,&q,epoch,ae_generation,received)))continue;
  struct talkman_awb_reply r={0};struct talkman_awb_compact_reply full={0};int status=do_wb?calculate(connections+slot,profile,&q,&r,&full):11;
  if(flash){
   close_math(connections+slot);
   if(!status&&!flash_echo(word(r.original_output,80),word(r.original_output,84),
      word(r.original_output,88),full.original_output[112],q.kelvin&255,q.kelvin>>8))status=14;
   if(status)LOG("RE16_FLASH_AWB_NATIVE frame=%u reason=%d",q.frame,status);
  }else{
   ref->frame=0;
   if(!status&&!profile&&!q.windows_mode&&flash_enabled()&&hill_status(&ref->event)){
    ref->time=received;ref->frame=q.frame;ref->epoch=epoch;ref->generation=ae_generation;
   }
  }
  struct talkman_gamma_reply gamma={0};int gamma_status=1;
  if(gammas[slot].gamma_generation!=gamma_generation){close_math(gammas+slot);gammas[slot].gamma_generation=gamma_generation;}
  if(do_gamma&&gamma_enabled())gamma_status=calculate_gamma(gammas+slot,profile,&q,&gamma);
  else if(gammas[slot].fd>=0)close_math(gammas+slot);
  uint64_t completed=now_us();
  if(!status)capture_request(profile,&q,&timing,&gain,start,received,&program);
  pthread_mutex_lock(&guard);struct awb_port *s=ports+slot;
  uint32_t current_gamma_generation=0;
  if(s->port&&s->epoch==epoch&&s->active&&!s->flash&&!s->ae_manual){
   if(!gamma_status&&completed>=received&&completed-received<=250000u&&ae_gamma&&!ae_gamma(profile,start,&current_gamma_generation)&&current_gamma_generation==gamma_generation){
    s->gamma=gamma;s->gamma_time=received;s->gamma_generation=gamma_generation;
    if(s->gamma_reports++<12)LOG("ORIGINAL_GAMMA_SOLVER profile=%d sourceFrame=%u analogQ8=%u digitalQ8=%u samples=%u/%u/%u/%u elapsedUs=%llu temporal_control=0 original_code=true",profile,gamma.frame,gamma.analog_q8,gamma.digital_q8,gamma.rgb_vfe[0],gamma.rgb_vfe[16],gamma.rgb_vfe[128],gamma.rgb_vfe[255],(unsigned long long)(completed-received));
   }else s->gamma_time=0;
  }
  if(do_wb&&s->port&&s->epoch==epoch&&s->ae_generation==ae_generation&&s->active&&!s->locked&&selected_windows_mode(s)>=0&&s->flash==flash&&
     (!flash||(s->flash_window&&flash_allowed(flash_enabled(),profile,selected_windows_mode(s),s->locked,s->ae_manual)))){
   const uint32_t rgb[3]={word(r.original_output,44),word(r.original_output,48),word(r.original_output,52)};
   const int defer=!flash&&!status&&s->startup_wb&&!s->ae_manual&&!s->result_time&&
       s->startup_wb_first_stats&&received>=s->startup_wb_first_stats&&
       talkman_start_wb_defer(profile,&q,rgb,received-s->startup_wb_first_stats);
   if(defer){
    if(s->reports++<12)LOG("RE16_START_WB_DEFER profile=%d frame=%u CCT=%u gainsQ8=%u/%u/%u source=dark-BHIST",
        profile,q.frame,word(r.original_output,24),rgb[0],rgb[1],rgb[2]);
   }else if(!status&&completed>=received&&completed-received<=250000u){
    s->flash_result=flash;s->result=r;s->result_full=full;s->result_time=received;s->result_program=program;s->result_valid_us=250000u;
    s->result_lsc_gain_q8=talkman_lsc_pair_gain(q.analog_q8,q.digital_q8);
    if(s->ae_manual&&timing.version==4){struct talkman_aec_timing clock=timing;uint32_t period=0;clock.version=3;clock.lines=clock.reserved=0;
     if(!talkman_register_program_period(&clock,profile,start,received,&program,&period))s->result_valid_us=period+250000u;}
    if(s->reports<12){LOG("ORIGINAL_AWB_SOLVER profile=%d windowsMode=%u frame=%u CCT=%u gainsQ8=%u/%u/%u elapsedUs=%llu face=%u source=same-frame-BG-BHIST exposure=%s",profile,q.windows_mode,q.frame,word(r.original_output,24),word(r.original_output,44),word(r.original_output,48),word(r.original_output,52),(unsigned long long)(completed-received),q.version==TALKMAN_AWB_FACE_VERSION,(timing.version==2||timing.version==4)?"manual-mode-clock-and-register-program":timing.version?"active-sensor-clock-and-matching-register-program":"native-AEC-and-matching-register-program");++s->reports;}
   }else if(s->unavailable++<3)LOG("ORIGINAL_AWB_WORKER_UNAVAILABLE profile=%d reason=%d",profile,status);
  }
  pthread_mutex_unlock(&guard);
  if(!status&&do_wb)capture_completed_awb(connections+slot,profile,&q,&r,&full,start,received,completed,epoch);
 }
 return NULL;
}
static void start_math(void){pthread_t t;if(!pthread_create(&t,NULL,math_loop,NULL)){pthread_detach(t);__atomic_store_n(&thread_ready,1,__ATOMIC_RELEASE);}}
/* Pinned Clark awb_send_batch_bus_msg (0x1379c): module54, bus57/58,
 * each payload28 bytes. Bus57 carries ROI and uint32 lock at24; bus58
 * carries uint8 state at0, mode/CCT/gains/decision. Native algorithm
 * callbacks overwrite their private lock with the dormant native result.
 * Publish the state of the actual original-Windows hold, only after it
 * has really passed this MCT output path in this same live session.
 * Never infer applied state from a CaptureRequest or an app identity. */
static void publish_lock(struct awb_port *s,void *bus,uint64_t now){
 if(s->profile<0||s->profile>1||!s->active||s->flash||selected_windows_mode(s)<0||
    word(bus,0)!=(s->session>>16)||word(bus,8)!=28)return;
 void *payload=(void *)(uintptr_t)word(bus,12);if(!payload)return;
 if(!s->applied_time||now<s->applied_time||now-s->applied_time>250000u)return;
 if(s->locked&&(!s->hold_valid||!s->lock_applied_time||s->lock_applied_time!=s->applied_time))return;
 if(word(bus,4)==57){uint32_t locked=(uint32_t)s->locked;memcpy((uint8_t *)payload+24,&locked,4);}
 if(word(bus,4)==58&&s->locked)((uint8_t *)payload)[0]=3; /* CAM_AWB_STATE_LOCKED */
}
/* Manual WB uses a different native publication path from automatic AWB.
 * The pinned real batch-bus58 contains the native manual CCT at8 and RGB
 * floats at12. Bind a full original result only when those ACTUAL published
 * values match it in this stream after the actual manual mode9 control.
 * The dormant native solver can still report its old AUTO mode in bus+4. A mere computed
 * result or requested Kelvin is never enough. This is native publication
 * correspondence, not a claim of exact physical sensor-frame application. */
static void note_manual_publication(struct awb_port *s,const void *bus,uint64_t now){
 if(s->profile<0||s->profile>1||!s->active||s->flash||selected_windows_mode(s)!=6||
    word(bus,0)!=(s->session>>16)||word(bus,4)!=58||word(bus,8)!=28)return;
 const void *p=(const void *)(uintptr_t)word(bus,12);if(!p||word(p,8)!=s->kelvin)return;
 const struct talkman_awb_reply *r=&s->result;
 if(!s->result_time||now<s->result_time||now-s->result_time>250000u||word(r->original_output,24)!=s->kelvin)return;
 float gains[3];memcpy(gains,(const uint8_t *)p+12,sizeof(gains));
 for(unsigned c=0;c<3;++c)if(gains[c]!=(float)word(r->original_output,44+c*4)/256.f)return;
 s->applied=*r;s->applied_time=now;
 s->history[s->history_cursor]=(struct applied_entry){.value=*r,.full=r==&s->result?s->result_full:(struct talkman_awb_compact_reply){0},.lsc_gain_q8=r==&s->result?s->result_lsc_gain_q8:0,.time=now,.source_us=s->result_time,.epoch=s->epoch,.ae_generation=s->ae_generation};s->history_cursor=(s->history_cursor+1)%32;if(s->history_count<32)++s->history_count;
 if(s->applications<6)LOG("ORIGINAL_KELVIN_PUBLISHED profile=%d CCT=%u sourceFrame=%u nativeBus=58 actual_RGB_match=true",s->profile,s->kelvin,r->frame);
 ++s->applications;
}
/* A mode/Kelvin change invalidates the old result; until the new original
 * result is forwarded, keep the ISP on the gains actually forwarded last
 * (bounded 250ms) instead of letting one native preset/AUTO publication
 * through. Live 18Nov: that produced one foreign-gain frame per switch. */
static void begin_transition(struct awb_port *s){
 uint64_t now=now_us();
 s->transition_time=0;
 if(!s->locked&&!s->flash&&s->applied_time&&now>=s->applied_time&&now-s->applied_time<=250000u&&s->applied.frame){s->transition=s->applied;s->transition_time=now;}
}
/* NOT 1:1 with Windows. A still stream can come and go while both the
 * viewfinder and encoder remain active. STREAMOFF may lack stream_info. */
static unsigned video_action(struct awb_port *s,uint32_t id,const void *info,int on){
 talkman_cpu_event(&s->streams,id,on);
 if(!on||talkman_aec_stream_action(id,info)==TALKMAN_AEC_VIDEO_ON)
  talkman_cpu_event(&s->encoders,id,on);
 return s->encoders.count?TALKMAN_AEC_VIDEO_ON:s->streams.count?1:2;
}
static int observe_3a(void *port,void *event){
 event_fn original=__atomic_load_n(&native_event,__ATOMIC_ACQUIRE);if(!event)return original?original(port,event):0;
 pthread_once(&ae_once,ae_resolve);
 int selected=mode(),ae_selected=ae_mode?ae_mode():0;if(!selected&&!ae_selected)return original?original(port,event):0;
 uint32_t kind=word(event,0),direction=word(event,8),type=word(event,12);void *data=(void *)(uintptr_t)word(event,20);
 pthread_mutex_lock(&guard);struct awb_port *s=NULL;for(unsigned i=0;i<8;++i)if(ports[i].port==port){s=ports+i;break;}
 if(s&&data){
  if(kind==2&&direction==1&&type==0){
   clear_stream(s);uint32_t id=word(data,0),w=word(data,4),h=word(data,8);s->profile=-1;s->session=word(event,4)&0xffff0000u;s->start=now_us();s->reports=s->controls=s->applications=s->unavailable=s->timing_reports=s->ae_control_count=0;
   if(id==0&&w==5344&&(h==3744||h==3008||h==4016))s->profile=0;
   if(id==1&&((w==1296&&(h==972||h==728))||(w==2592&&(h==1944||h==1456))))s->profile=1;
   s->win_video=0;
   if(s->profile>=0){
    char value[PROP_VALUE_MAX]={0};
    s->win_video=__system_property_get(TALKMAN_AEC_VIDEO_PROP,value)==1&&value[0]=='1';
    s->streams.count=s->encoders.count=0;
    s->startup_wb=talkman_legacy_start(s->profile);
    if(ae_stream)ae_stream(s->profile,s->start,s->session,0);
   }
   LOG("ORIGINAL_AWB_SESSION profile=%d sensor=%u dimensions=%ux%u session=%u",s->profile,id,w,h,s->session);
  }
  if(s->session==(word(event,4)&0xffff0000u)){
   if(!s->win_video&&kind==1&&direction==1&&type==1){
    s->active=1;
    if(ae_stream&&s->profile>=0){
     char value[PROP_VALUE_MAX]={0};
     unsigned action=__system_property_get(TALKMAN_AEC_FRAME_PROP,value)==1&&value[0]=='1'?
         talkman_aec_stream_action(word(event,4),data):1;
     ae_stream(s->profile,s->start,s->session,action);
    }
   }
   if(!s->win_video&&kind==1&&direction==1&&type==2)clear_stream(s);
   if(kind==1&&direction==1&&type==5)ae_control(s,data);
   /* Actual MCT/Q3A/AWB container, verified by native control handlers and
    * public Camera2 AUTO/LOCK/UNLOCK/DAYLIGHT transitions. AWB op2=mode,
    * op4=lock; native AUTO enum0. Never infer controls from app identity.
    */
   /* The real Camera1 live-update header word+12 is0; cached initial and
    * Camera2 controls use1. Both share the same typed op/value at16/20.
    */
   if(kind==1&&direction==1&&type==5&&s->ae_control_count<128){
    char v[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.aecprobe",v);
    if(v[0]=='3'&&!v[1]){
     unsigned span=24;if(word(data,0)==0&&word(data,8)==0&&(word(data,16)==2||word(data,16)==35||word(data,16)==53||word(data,16)==54||word(data,16)==94))span=32;
     uint32_t hash=2166136261u;for(unsigned i=0;i<span;++i)hash=(hash^((const uint8_t *)data)[i])*16777619u;
     unsigned found=0;for(unsigned i=0;i<s->ae_control_count;++i)if(s->ae_control_seen[i]==hash)found=1;
     if(!found){s->ae_control_seen[s->ae_control_count++]=hash;LOG("MCT_AEC_CONTROL profile=%d fields=%u/%u/%u/%u/%u/%u",s->profile,word(data,0),word(data,4),word(data,8),word(data,12),word(data,16),word(data,20));if(span==32)LOG("MCT_AEC_TYPED profile=%d op=%u payload=%u/%u",s->profile,word(data,16),word(data,24),word(data,28));}
    }
   }
   if(kind==1&&direction==1&&type==5&&word(data,0)==0&&word(data,8)==1&&word(data,12)<=1){
    uint32_t operation=word(data,16),value=word(data,20);
    if(operation==2&&s->wb_mode!=(int)value){begin_transition(s);disconnect(s);s->wb_mode=(int)value;s->result_time=s->applied_time=0;s->hold_valid=0;s->lock_applied_time=0;s->reports=s->applications=s->unavailable=0;}
    if(operation==25&&value<=1){
     uint32_t temperature=value==0?word(data,24):0;
     if(temperature&&((temperature<2000)||(temperature>10000)))temperature=0;
     if(s->kelvin!=temperature){begin_transition(s);disconnect(s);s->kelvin=temperature;s->result_time=s->applied_time=0;s->hold_valid=0;s->lock_applied_time=0;s->reports=s->applications=s->unavailable=0;}
    }
    if(operation==4&&value<=1){
     if(value&&s->flash_window){
      s->flash_window=s->flash_result=0;s->result_time=s->applied_time=0;
      disconnect(s);
     }
     if(value&&!s->locked){s->pending=0;s->lock_applied_time=0;uint64_t now=now_us();s->hold_valid=s->applied_time&&now>=s->applied_time&&now-s->applied_time<=250000u;if(s->hold_valid)s->hold=s->applied;}
     if(!value){s->hold_valid=0;s->lock_applied_time=0;}s->locked=(int)value;
    }
    if(s->controls<64){LOG("MCT_AWB_CONTROL profile=%d op=%u value=%u locked_original=%d",s->profile,operation,value,s->hold_valid);++s->controls;}
   }
   if(kind==2&&direction==1&&type==11){
    memcpy(&s->requested_gain,(uint8_t *)data+4,4);memcpy(&s->seconds,(uint8_t *)data+0x7c,4);s->lines=word(data,8);s->aec_time=now_us();
    int led=word(data,0x60)!=0||word(data,0x68)!=0;
    if(led!=s->flash){
     if(led)s->flash_window=flash_allowed(!s->profile&&flash_enabled(),s->profile,
                                        selected_windows_mode(s),s->locked,s->ae_manual);
     if(s->flash_window){
      LOG("RE16_FLASH_AWB_WINDOW active=%d frame=%u result=%d",led,s->last_frame,s->flash_result);
      s->pending=0;s->result_time=s->transition_time=s->applied_time=0;
      s->hold_valid=s->flash_result=0;s->history_count=s->history_cursor=0;
      if(!led){s->flash_window=0;disconnect(s);}
     }
     s->flash=led;
    }
   }
   if(kind==2&&direction==1&&type==26){
    const void *header=(const void *)(uintptr_t)word(data,8);
    if(header&&(word(header,12)&0x480u)==0x480u&&word(header,0x9c)==7&&word(header,0xa4)==0x3cc28u&&word(header,0xa8)==0x3cc28u&&word(header,0xd8)==10&&word(header,0xe0)==0x10008u&&word(header,0xe4)==0x10008u){
     if(ae_selected&&ae_submit&&s->active&&s->profile>=0&&!s->ae_manual&&!s->flash){
      const void *bg=(const void *)(uintptr_t)word(header,0xa0),*hist=(const void *)(uintptr_t)word(header,0xdc);
      struct talkman_gain_snapshot gain;struct talkman_exposure_program program;
      if(bg&&hist&&!word(bg,0x3cc24)&&!snapshot(s->profile,s->start,now_us(),&gain,&program,word(header,8),s->session)&&program.version==2)
       ae_submit(s->profile,s->start,word(header,8),s->wb_mode==0?0:selected_windows_mode(s),s->locked,&program,bg,hist);
     }
     int status=selected?enqueue(s,header,now_us()):0;if(status&&s->unavailable++<3)LOG("ORIGINAL_AWB_INPUT_UNAVAILABLE profile=%d reason=%d",s->profile,status);
    }
   }
   if(kind==2&&direction==0&&type==54&&selected==1){uint64_t now=now_us();note_manual_publication(s,data,now);publish_lock(s,data,now);}
   if(kind==2&&direction==0&&type==12&&selected==1&&s->active&&selected_windows_mode(s)>=0&&
      (!s->flash||(s->flash_window&&s->flash_result&&
       flash_allowed(flash_enabled(),s->profile,selected_windows_mode(s),s->locked,s->ae_manual)))){
    uint64_t now=now_us();const struct talkman_awb_reply *r=NULL;
    if(s->locked){if(s->hold_valid)r=&s->hold;}
    else if(s->result_time&&now>=s->result_time&&now-s->result_time<=(s->result_valid_us?s->result_valid_us:250000u)){
     int compatible=1;
     if(s->ae_manual&&s->result_program.version==2){struct talkman_gain_snapshot gain;struct talkman_exposure_program p;
      compatible=!snapshot(s->profile,s->start,now,&gain,&p,0,0)&&talkman_register_program_matches(&s->result_program,&p,s->start,now);
     }
     if(compatible)r=&s->result;
    }
    if(r==&s->result)s->transition_time=0;
    else if(!r&&!s->locked&&s->transition_time&&now>=s->transition_time&&now-s->transition_time<=250000u)r=&s->transition;
    if(!r&&(s->profile==1||s->startup_wb)&&s->startup_wb_reports<4){
     float gains[3];memcpy(gains,(const uint8_t *)data+8,sizeof(gains));
     LOG(s->profile?"RE16_FRONT_START_WB_NATIVE CCT=%u gains=%f/%f/%f":
                    "RE16_REAR_START_WB_NATIVE CCT=%u gains=%f/%f/%f",
         word(data,20),gains[0],gains[1],gains[2]);
     ++s->startup_wb_reports;
    }
    if(r){
     float gains[3];for(unsigned c=0;c<3;++c)gains[c]=(float)word(r->original_output,44+c*4)/256.f;
     memcpy((uint8_t *)data+8,gains,sizeof(gains));uint32_t cct=word(r->original_output,24);memcpy((uint8_t *)data+20,&cct,4);
     s->applied=*r;s->applied_time=now;if(r==&s->hold)s->lock_applied_time=now;
     s->history[s->history_cursor]=(struct applied_entry){.value=*r,.full=r==&s->result?s->result_full:(struct talkman_awb_compact_reply){0},.lsc_gain_q8=r==&s->result?s->result_lsc_gain_q8:0,.time=now,.source_us=r==&s->transition?s->transition_time:s->result_time,.epoch=s->epoch,.ae_generation=s->ae_generation};s->history_cursor=(s->history_cursor+1)%32;if(s->history_count<32)++s->history_count;
     if(s->flash)LOG("RE16_FLASH_AWB_APPLIED source_frame=%u CCT=%u gainsQ8=%u/%u/%u",r->frame,
         cct,word(r->original_output,44),word(r->original_output,48),word(r->original_output,52));
     if(!s->flash&&r==&s->result)publish_3a_live(s->profile,r,&s->result_full,&s->gamma,
      s->gamma_time&&now>=s->gamma_time&&now-s->gamma_time<=250000u&&s->gamma.magic==TALKMAN_GAMMA_MAGIC&&!s->gamma.status,now,s->result_time);
     if(r==&s->transition&&s->applications<64)LOG("ORIGINAL_AWB_SWITCH_HOLD profile=%d source_frame=%u nativeMode=%d windowsMode=%d",s->profile,r->frame,s->wb_mode,selected_windows_mode(s));
     if(s->applications<12||s->applications%100==0)LOG("ORIGINAL_AWB_APPLIED profile=%d source_frame=%u CCT=%u gainsQ8=%u/%u/%u locked=%d nativeMode=%d windowsMode=%d",s->profile,r->frame,cct,word(r->original_output,44),word(r->original_output,48),word(r->original_output,52),s->locked,s->wb_mode,selected_windows_mode(s));
     ++s->applications;
    }
   }
  }
 }
 pthread_mutex_unlock(&guard);return original?original(port,event):0;
}
/* Track MCT stream lifetimes even for binned modes without a Windows 3A
 * profile. Snapshot the event before forwarding it to the native handler. */
static int observe(void *port,void *event){
 if(!event||word(event,0)!=1||word(event,8)!=1)return observe_3a(port,event);
 uint32_t type=word(event,12),identity=word(event,4);
 uint32_t info[2]={0};
 uint64_t start=0;
 if(type==1||type==2){
  pthread_mutex_lock(&guard);
  for(unsigned i=0;i<8;i++){
   const struct awb_port *s=ports+i;
   if(s->port==port&&s->win_video&&s->session==(identity&0xffff0000u)){
    start=s->start;
    if(type==1&&word(event,20))memcpy(info,(const void *)(uintptr_t)word(event,20),sizeof(info));
    break;
   }
  }
  pthread_mutex_unlock(&guard);
 }
 int result=observe_3a(port,event);
 if((type==1&&result)||type==2){
  pthread_mutex_lock(&guard);
  for(unsigned i=0;i<8;i++){
   struct awb_port *s=ports+i;
   if(s->port!=port)continue;
   if(start&&start==s->start&&s->win_video){
    unsigned action=video_action(s,identity,info,type==1);
    if(action==2)clear_stream(s);
    else{
     s->active=1;
     if(ae_stream&&s->profile>=0)ae_stream(s->profile,s->start,s->session,action);
    }
   }
   talkman_cpu_event(&s->cpu,identity,type==1);
   update_cpu_streams();
   break;
  }
  pthread_mutex_unlock(&guard);
 }
 return result;
}
/* Consumers can retrieve only a real, recently forwarded original result.
 * Never expose a merely queued/computed result or one from another session.
 * Native callbacks are invoked outside guard, so consumers do not recurse
 * into a lock held by the MCT forwarding path. */
__attribute__((visibility("default")))
int talkman_gamma_latest_v1(unsigned profile,uint32_t session,uint64_t components,struct talkman_gamma_snapshot *out){
 if(profile>1||!session||!components||!out||!gamma_enabled()||!ae_gamma)return 1;
 uint64_t now=now_us();struct talkman_gamma_snapshot found={0};unsigned matches=0;
 const int live_ev=talkman_gamma_live_ev_enabled();
 pthread_mutex_lock(&guard);
 for(unsigned i=0;i<8;i++){
  const struct awb_port *s=ports+i;const struct talkman_gamma_reply *r=&s->gamma;uint32_t generation=0;
  if(!s->port||s->profile!=(int)profile||s->session!=session||!s->active||s->flash||s->ae_manual)continue;
  if(live_ev){
   struct talkman_gamma_snapshot candidate;
   if(ae_gamma_latest&&!ae_gamma_latest(profile,s->start,session,components,&candidate)){
    found=candidate;++matches;
   }
   continue;
  }
  if(!s->gamma_time||now<s->gamma_time||now-s->gamma_time>250000u||
     r->magic!=TALKMAN_GAMMA_MAGIC||r->version!=1||r->status||!r->frame||
     r->analog_q8!=(uint32_t)(components>>32)||r->digital_q8!=(uint32_t)components||
     ae_gamma(profile,s->start,&generation)||generation!=s->gamma_generation)continue;
  found=(struct talkman_gamma_snapshot){.version=1,.profile=profile,.session=session,.frame=r->frame,.generation=generation,.analog_q8=r->analog_q8,.digital_q8=r->digital_q8,.source_us=s->gamma_time};
  memcpy(found.rgb_vfe,r->rgb_vfe,sizeof(found.rgb_vfe));++matches;
 }
 pthread_mutex_unlock(&guard);if(matches!=1)return 2;*out=found;return 0;
}
__attribute__((visibility("default")))
int talkman_awb_applied_v1(unsigned profile,uint32_t session,const float gains[3],uint32_t cct,struct talkman_applied_wb *out){
 if(profile>1||!gains||!out||mode()!=1)return 1;
 uint64_t now=now_us();struct talkman_applied_wb found={0};unsigned matches=0;
 pthread_mutex_lock(&guard);
 for(unsigned i=0;i<8;++i){const struct awb_port *s=ports+i;
  if(!s->port||s->profile!=(int)profile||!s->active||(s->flash&&!s->flash_result)||
    (session&&s->session!=(session&0xffff0000u))||selected_windows_mode(s)<0)continue;
  /* Native ISP delivery can lag newer AWB publications. Match the newest
   * actually forwarded compatible entry from this epoch, never merely the
   * newest value overall. Same visible RGB/CCT may have different hidden
   * temporal fields; this remains bounded latest-match correspondence,
   * not proof of exact physical applied-frame association. */
  for(unsigned n=0;n<s->history_count;++n){const struct applied_entry *entry=s->history+(s->history_cursor+31-n)%32;const struct talkman_awb_reply *r=&entry->value;
   if(entry->epoch!=s->epoch||entry->ae_generation!=s->ae_generation)continue;
   if(!entry->time||now<entry->time||(now-entry->time>250000u&&!(selected_windows_mode(s)==6&&word(r->original_output,24)==s->kelvin))||!r->frame||word(r->original_output,24)!=cct)continue;
   int match=1;for(unsigned c=0;c<3;++c)if(gains[c]!=(float)word(r->original_output,44+c*4)/256.f)match=0;
   if(!match)continue;
   found=(struct talkman_applied_wb){.version=1,.session=s->session,.frame=r->frame,.windows_mode=(uint32_t)selected_windows_mode(s)};
   memcpy(found.original_output,r->original_output,sizeof(found.original_output));++matches;break;
  }
 }
 pthread_mutex_unlock(&guard);if(matches!=1)return 2;*out=found;
 /* Opt-in verification from actual downstream native RGB/CCT consumers.
  * No socket wait and no change to the legacy result or colour math. */
 char diag[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.ackdiag",diag);
 if(!strcmp(diag,"1")){
  struct talkman_applied_wb_full full;
  if(!talkman_awb_applied_full_v1(profile,found.session,found.frame,gains,cct,&full)&&!memcmp(full.original_output,found.original_output,112)){
   static pthread_mutex_t diag_guard=PTHREAD_MUTEX_INITIALIZER;static uint64_t epochs[2];static unsigned reports[2];
   pthread_mutex_lock(&diag_guard);if(epochs[profile]!=full.epoch){epochs[profile]=full.epoch;reports[profile]=0;}int report=reports[profile]++<24;pthread_mutex_unlock(&diag_guard);
   if(report)LOG("ORIGINAL_FULL_WB_DOWNSTREAM profile=%u frame=%u sequence=%u bytes=113 realSkip=%u epoch=%llu actual_native_RGB_CCT_match=true physical_image_frame=false",profile,full.frame,full.sequence,full.original_output[112],(unsigned long long)full.epoch);
  }
 }
 return 0;
}
/* Explicit source-frame matching narrows this to an actually forwarded
 * complete result. This remains current native-update correspondence, not
 * physical image-frame proof. Unproved lock/Kelvin hidden-state paths reject. */
__attribute__((visibility("default")))
int talkman_awb_applied_full_v1(unsigned profile,uint32_t session,uint32_t source_frame,const float gains[3],uint32_t cct,struct talkman_applied_wb_full *out){
 if(!out)return 1;memset(out,0,sizeof(*out));if(profile>1||!session||!source_frame||!gains||mode()!=1)return 1;
 uint64_t now=now_us();struct talkman_applied_wb_full found={0};unsigned matches=0;
 pthread_mutex_lock(&guard);
 for(unsigned i=0;i<8;i++){
  const struct awb_port *s=ports+i;int wb=selected_windows_mode(s);
  if(!s->port||s->profile!=(int)profile||!s->active||(s->flash&&!s->flash_result)||s->locked||s->session!=(session&0xffff0000u)||wb<0||wb==6)continue;
  for(unsigned n=0;n<s->history_count;n++){
   const struct applied_entry *entry=s->history+(s->history_cursor+31-n)%32;const struct talkman_awb_reply *r=&entry->value;const struct talkman_awb_compact_reply *full=&entry->full;
   if(r->frame!=source_frame||!entry->time||entry->time>now||now-entry->time>250000u||entry->source_us<s->start||entry->source_us>entry->time||entry->epoch!=s->epoch||entry->ae_generation!=s->ae_generation||
      full->magic!=TALKMAN_AWB_COMPACT_MAGIC||full->version!=1||full->status||full->profile!=profile||full->frame!=r->frame||full->sequence!=r->sequence||full->grid_fnv!=r->grid_fnv||full->output_bytes!=113||full->original_output[112]>1||
      memcmp(full->original_output,r->original_output,112)||word(r->original_output,24)!=cct)continue;
   int match=1;for(unsigned c=0;c<3;c++)if(gains[c]!=(float)word(r->original_output,44+c*4)/256.f)match=0;if(!match)continue;
   found=(struct talkman_applied_wb_full){.version=1,.profile=profile,.session=s->session,.frame=source_frame,.sequence=r->sequence,.windows_mode=(uint32_t)wb,.output_bytes=113,.lsc_gain_q8=entry->lsc_gain_q8,.epoch=s->epoch,.source_us=entry->source_us,.forwarded_us=entry->time};
   memcpy(found.original_output,full->original_output,113);matches++;break;
  }
 }
 pthread_mutex_unlock(&guard);if(matches!=1)return 2;*out=found;return 0;
}
__attribute__((visibility("default"))) int talkman_awb_port_init(void *port,void *session,init_fn original){
 int result=original(port,session);if(!result||!port)return result;
 event_fn *slot=(event_fn *)((uint8_t *)port+0x40);event_fn event=__atomic_load_n(slot,__ATOMIC_ACQUIRE);Dl_info info={0};
 if(!event||!dladdr((void *)event,&info)||!info.dli_fbase||!info.dli_fname||!strstr(info.dli_fname,"libmmcamera2_stats_modules.so")||(uintptr_t)event-(uintptr_t)info.dli_fbase!=0x14509u)return result;
 pthread_once(&thread_once,start_math);
 pthread_mutex_lock(&guard);
 for(unsigned i=0;i<8;++i){if(ports[i].port)continue;struct awb_port *s=ports+i;memset(s,0,sizeof(*s));s->port=port;s->profile=-1;s->epoch=++next_epoch;/* This exact native awb_init ops table has a NULL CCT converter at
   * private+2ccc. Own only that missing slot; never replace a donor method. */
  void *private=*(void **)((uint8_t *)port+0x3c);
  if(private&&mode()==1){kelvin_fn *converter=(void *)((uint8_t *)private+0x2ccc);kelvin_fn expected=NULL;
   if(__atomic_compare_exchange_n(converter,&expected,kelvin_callback,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED)){s->kelvin_slot=converter;s->awb_object=*(void **)((uint8_t *)private+0x14);}}
  __atomic_store_n(&native_event,event,__ATOMIC_RELEASE);__atomic_store_n(slot,observe,__ATOMIC_RELEASE);break;
 }
 pthread_mutex_unlock(&guard);return result;
}
__attribute__((visibility("default"))) void talkman_awb_port_done(void *port,void *unused,done_fn original){
 (void)unused;pthread_mutex_lock(&guard);for(unsigned i=0;i<8;++i)if(ports[i].port==port){
  event_fn *slot=(event_fn *)((uint8_t *)port+0x40),expected=observe;event_fn event=__atomic_load_n(&native_event,__ATOMIC_ACQUIRE);
  __atomic_compare_exchange_n(slot,&expected,event,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);if(ports[i].kelvin_slot){kelvin_fn held=kelvin_callback;__atomic_compare_exchange_n(ports[i].kelvin_slot,&held,NULL,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);}clear_stream(ports+i);
  ports[i].cpu.count=0;update_cpu_streams();
  memset(ports+i,0,sizeof(ports[i]));ports[i].epoch=++next_epoch;pthread_cond_signal(&ready);break;
 }
 pthread_mutex_unlock(&guard);original(port);
}
