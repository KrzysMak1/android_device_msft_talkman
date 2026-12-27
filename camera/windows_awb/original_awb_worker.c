/* Owner-calibrated original Windows AUTO/preset AWB. Authenticated local math only. */
#define main original_lsc_worker_main
#include "../windows_lsc/native_lsc_worker.c"
#undef main
#include <android/log.h>
#include <sys/system_properties.h>
#include "../windows_aec/start_policy.h"
#include <time.h>
#include "original_awb_engine.h"
#include "completed_awb.h"
#include "flash_awb.h"
#include "original_kelvin_engine.h"
#include "../windows_gamma/original_gamma_engine.h"
#include "../windows_gamma/gamma_protocol.h"
#include "../windows_gamma/gamma_live_ev.h"
#include "../windows_aec/original_aec_engine.h"
#include "../windows_aec/front_start.h"
#include "../windows_aec/rear_start.h"
#include "math_io.h"
#include "../talkman_camsched.h"
/* NOT 1:1 with Windows. Dropping a client also retires its mapping. */
struct math_client {int fd,protocol;struct talkman_shm channel;struct talkman_completed_awb completed_wb;struct original_awb_engine wb;struct original_aec_engine ae;
 struct original_gamma_engine gamma;struct original_gamma_input gamma_input;
 struct flash_reference *ambient;
 uint64_t wb_start_us;
 uint32_t gamma_frame,gamma_sequence;uint8_t gamma_descriptor;int gamma_ready;struct talkman_gamma_reply gamma_reply;};
static uint64_t wb_monotonic_us(void){
 struct timespec ts;
 if(clock_gettime(CLOCK_MONOTONIC,&ts))return 0;
 return (uint64_t)ts.tv_sec*1000000u+ts.tv_nsec/1000u;
}
static void close_math_client(struct math_client *c){
 talkman_shm_close(&c->channel);
 free(c->ambient);c->ambient=NULL;
 talkman_completed_awb_reset(&c->completed_wb);if(c->fd>=0)close(c->fd);c->fd=-1;c->protocol=0;original_aec_release(&c->ae);original_gamma_destroy(&c->gamma);c->gamma_frame=c->gamma_sequence=0;c->gamma_ready=0;}
static void process_math_client(struct math_client *c,union math_request *q){
   ssize_t size=receive_math(&c->channel,c->fd,q);
   if(size==TALKMAN_SHM_READY)return;
   if(size<=0){close_math_client(c);return;}
   if(size==sizeof(q->compact)&&q->compact.magic==TALKMAN_AWB_COMPACT_MAGIC){
    struct talkman_awb_compact_reply r;
    talkman_completed_awb_get(c->protocol==1?&c->completed_wb:NULL,&q->compact,&r);
    if(send_math(&c->channel,c->fd,r.sequence,&r,sizeof(r))!=sizeof(r))close_math_client(c);
   }else if(size==sizeof(q->fnf)&&q->fnf.magic==TALKMAN_FNF_QUERY_MAGIC){
    struct talkman_fnf_reply r={.magic=q->fnf.magic,.version=TALKMAN_FNF_VERSION,.sequence=q->fnf.sequence,.frame=q->fnf.frame,.status=1};
    if(c->protocol==2&&q->fnf.version==TALKMAN_FNF_VERSION&&c->ae.fnf_ok&&c->ae.fnf_frame==q->fnf.frame){
     r.status=0;memcpy(r.v,c->ae.fnf_values,sizeof(r.v));
    }
    if(send_math(&c->channel,c->fd,r.sequence,&r,sizeof(r))!=sizeof(r))close_math_client(c);
   }else if(size==sizeof(q->gamma)&&q->gamma.magic==TALKMAN_GAMMA_MAGIC){
    const int live=c->protocol==2&&q->gamma.version==TALKMAN_GAMMA_AEC_VERSION&&talkman_gamma_live_ev_enabled();
    struct talkman_gamma_reply r={.magic=q->gamma.magic,.version=q->gamma.version,.sequence=q->gamma.sequence,.frame=q->gamma.frame,.status=1};
    if((live||((c->protocol==1||c->protocol==4)&&q->gamma.version==1))&&q->gamma.frame&&
       q->gamma.frame==c->gamma_frame&&q->gamma.sequence==c->gamma_sequence){
     if(!c->gamma_ready){
      r.analog_q8=c->gamma_input.analog_q8;r.digital_q8=c->gamma_input.digital_q8;
      r.normalized_flag=c->gamma_input.normalized_flag;r.temporal_control=c->gamma_input.temporal_control;
      r.exposure_adjustment=c->gamma_input.exposure_adjustment;
      const uintptr_t tuning=live?c->ae.wb.tuning:c->wb.tuning;
      r.status=(!c->gamma.adapter&&original_gamma_construct(&c->gamma,tuning+0x500))?2:
          original_gamma_frame_with_descriptor(&c->gamma,&c->gamma_input,live?c->gamma_descriptor:0,r.byte_curve,r.rgb_vfe);
      if(!r.status){c->gamma_reply=r;c->gamma_ready=1;}
     }else r=c->gamma_reply;
    }
    if(send_math(&c->channel,c->fd,r.sequence,&r,sizeof(r))!=sizeof(r))close_math_client(c);
   }else if(size==sizeof(q->kelvin)&&q->kelvin.magic==TALKMAN_KELVIN_MAGIC){
    if(c->protocol&&c->protocol!=3){close_math_client(c);return;}
    if(!c->protocol){if(!c->wb.tuning&&original_awb_construct(&c->wb)){close_math_client(c);return;}c->protocol=3;}
    struct talkman_kelvin_reply r={.magic=q->kelvin.magic,.sequence=q->kelvin.sequence};r.status=original_kelvin_gains(&c->wb,&q->kelvin,&r);
    if(send_math(&c->channel,c->fd,r.sequence,&r,sizeof(r))!=sizeof(r))close_math_client(c);
   }else if(size==sizeof(q->wb)&&q->wb.magic==TALKMAN_GAMMA_MAGIC){
    if(c->protocol&&c->protocol!=4){close_math_client(c);return;}
    if(!c->protocol){int status=c->wb.tuning?original_awb_reset(&c->wb):original_awb_construct(&c->wb);if(status){close_math_client(c);return;}c->protocol=4;}
    struct talkman_gamma_reply r={.magic=TALKMAN_GAMMA_MAGIC,.version=1,.sequence=q->wb.sequence,.frame=q->wb.frame};
    q->wb.magic=TALKMAN_AWB_MAGIC;r.status=original_awb_statistics(&c->wb,&q->wb);q->wb.magic=TALKMAN_GAMMA_MAGIC;
    c->gamma_frame=c->gamma_sequence=0;c->gamma_ready=0;
    if(!r.status){
     struct original_gamma_input in={q->wb.analog_q8,q->wb.digital_q8,*(const uint8_t *)(c->wb.statistics+0x6e),0,0};
     r.analog_q8=in.analog_q8;r.digital_q8=in.digital_q8;r.normalized_flag=in.normalized_flag;
     r.status=(!c->gamma.adapter&&original_gamma_construct(&c->gamma,c->wb.tuning+0x500))?2:original_gamma_frame(&c->gamma,&in,r.byte_curve,r.rgb_vfe);
     if(!r.status){c->gamma_frame=r.frame;c->gamma_sequence=r.sequence;c->gamma_reply=r;c->gamma_ready=1;}
    }
    if(send_math(&c->channel,c->fd,r.sequence,&r,sizeof(r))!=sizeof(r))close_math_client(c);
   }else if(size==sizeof(q->wb)&&(q->wb.magic==TALKMAN_AWB_MAGIC||q->wb.magic==TALKMAN_AWB_FULL_REQUEST_MAGIC)){
    int complete_reply=q->wb.magic==TALKMAN_AWB_FULL_REQUEST_MAGIC;q->wb.magic=TALKMAN_AWB_MAGIC;
    if(c->protocol&&c->protocol!=1){close_math_client(c);return;}
    char value[PROP_VALUE_MAX]={0};
    __system_property_get("persist.vendor.camera.talkman.re16.awb",value);
    const int re16=value[0]=='1'&&!value[1];
    const int fast_start=talkman_legacy_start(front_mode);
    /* The startup property owns only the first window; steady AWB controls follow re16.awb. */
    const int use_re16=re16;
    const uint64_t now=wb_monotonic_us();
    const int reset=!c->protocol||c->wb.re16_controls!=use_re16;
    const int flash=q->wb.version==TALKMAN_AWB_FLASH_VERSION;
    int enabled=!front_mode&&__system_property_get(FLASH_AWB_PROP,value)==1&&value[0]=='1';
    if(reset||!enabled){free(c->ambient);c->ambient=NULL;}
    if(flash){
     if(!complete_reply||!c->ambient||!flash_valid(&q->wb,c->ambient->frame,front_mode)||
        memcmp(c->ambient->geometry,&q->wb.grid,sizeof(c->ambient->geometry))||
        now<c->ambient->time||now-c->ambient->time>FLASH_REF_US){
      close_math_client(c);return;
     }
     c->ambient->mix=q->wb.kelvin;
     c->wb.flash=c->ambient;
     /* Only validated standalone AUTO reaches the normal v2 validator.
      * AEC, Kelvin, gamma and face packets cannot select this route. */
     q->wb.version=TALKMAN_AWB_VERSION;q->wb.kelvin=q->wb.reserved=0;
    }
    if(reset){
     int status=c->wb.tuning?original_awb_reset(&c->wb):original_awb_construct(&c->wb);
     if(status){close_math_client(c);return;}
     c->wb.re16_controls=use_re16;c->wb.startup_no_iir=0;c->protocol=1;c->wb_start_us=now;
    }
    const int fast=fast_start&&!q->wb.windows_mode&&c->wb_start_us&&now>=c->wb_start_us&&
        now-c->wb_start_us<TALKMAN_FRONT_START_WB_WINDOW_US;
    if(reset)
     __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAWB","RE16_AWB_CONTROLS profile=%d enabled=%d control0=%u control1=%u aperture=profile-tuning",front_mode,use_re16||fast,fast?1u:use_re16?0u:q->wb.preview_control,fast||use_re16?1u:0u);
    if(fast!=c->wb.startup_no_iir)
     __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAWB",front_mode?"RE16_FRONT_START_WB phase=%s frame=%u control0=%u control1=%u":"RE16_REAR_START_WB phase=%s frame=%u control0=%u control1=%u",fast?"fast":"steady",q->wb.frame,fast?1u:use_re16?0u:q->wb.preview_control,fast||use_re16?1u:0u);
    c->wb.startup_no_iir=fast;
    talkman_completed_awb_reset(&c->completed_wb);
    struct talkman_awb_reply r={.magic=q->wb.magic,.sequence=q->wb.sequence,.frame=q->wb.frame};r.status=original_awb_frame(&c->wb,&q->wb,&r);
    c->wb.flash=NULL;
    if(flash){
     const uint32_t *out=(const uint32_t *)(c->wb.adapter+8);
     __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAWB",
        "RE16_FLASH_AWB_SOLVE frame=%u ref=%u mix=%u/%u impact=%d echo=%u/%u skip=%u status=%u",
        q->wb.frame,c->ambient->frame,c->ambient->mix&255,c->ambient->mix>>8,
        (int)out[20],out[21],out[22],*(uint8_t *)(c->wb.adapter+0x78),r.status);
    }else if(enabled){
     if(!c->ambient)c->ambient=calloc(1,sizeof(*c->ambient));
     if(c->ambient){
      c->ambient->frame=0;
      if(!r.status&&!q->wb.windows_mode){
       memcpy(c->ambient->geometry,&q->wb.grid,sizeof(c->ambient->geometry));
       flash_save(c->ambient,(const void *)(c->wb.statistics+0x6a8));
       c->ambient->frame=q->wb.frame;c->ambient->time=now;
      }
     }
    }
    if(!r.status)talkman_completed_awb_record(&c->completed_wb,front_mode,&q->wb,&r,(const uint8_t *)(c->wb.adapter+8));
    c->gamma_frame=c->gamma_sequence=0;c->gamma_ready=0;
    if(!r.status){
     c->gamma_frame=q->wb.frame;c->gamma_sequence=q->wb.sequence;
     c->gamma_input=(struct original_gamma_input){q->wb.analog_q8,q->wb.digital_q8,
         *(const uint8_t *)(c->wb.statistics+0x6e),0,0};
    }
    if(complete_reply){
     struct talkman_awb_compact_query query={TALKMAN_AWB_COMPACT_MAGIC,1,q->wb.sequence,q->wb.frame};struct talkman_awb_compact_reply full;
     talkman_completed_awb_get(&c->completed_wb,&query,&full);
     if(send_math(&c->channel,c->fd,full.sequence,&full,sizeof(full))!=sizeof(full))close_math_client(c);
    }else if(send_math(&c->channel,c->fd,r.sequence,&r,sizeof(r))!=sizeof(r))close_math_client(c);
    /* A flash adapter must never seed the next preview or Kelvin result. */
    if(flash&&c->fd>=0)close_math_client(c);
   }else if((size==sizeof(q->ae)||(size==sizeof(q->touch)&&q->ae.version==TALKMAN_AEC_TOUCH_VERSION))&&
            (q->ae.magic==TALKMAN_AEC_MAGIC||q->ae.magic==TALKMAN_AEC_FRAME_MAGIC)){
    const uint16_t *touch=NULL;
    if(size==sizeof(q->touch)){
     touch=q->touch.edges;
     /* A nonzero face payload is validated as v2, not silently discarded. */
     q->ae.version=q->ae.reserved[0]||q->ae.reserved[1]?TALKMAN_AEC_FACE_VERSION:TALKMAN_AEC_VERSION;
    }
    const int framed=q->ae.magic==TALKMAN_AEC_FRAME_MAGIC;
    q->ae.magic=TALKMAN_AEC_MAGIC;
    struct talkman_micopt_packet packet={0};
    if(c->protocol&&c->protocol!=2){close_math_client(c);return;}c->protocol=2;
    struct talkman_aec_reply r={.magic=q->ae.magic,.sequence=q->ae.sequence,.frame=q->ae.statistics.frame,.profile=q->ae.profile,.generation=q->ae.generation,.epoch=q->ae.epoch};r.status=original_aec_frame(&c->ae,&q->ae,&r,&c->gamma_descriptor,framed?&packet.lut:NULL,touch);
    c->gamma_frame=c->gamma_sequence=0;c->gamma_ready=0;
    if(!r.status&&!q->ae.locked&&!q->ae.tail_reserved&&c->gamma_descriptor==1&&talkman_gamma_live_ev_enabled()){
     float ev;
     memcpy(&ev,(const void *)(c->ae.wb.settings+0x150),sizeof(ev));
     c->gamma_frame=r.frame;c->gamma_sequence=r.sequence;
     c->gamma_input=(struct original_gamma_input){
      q->ae.statistics.analog_q8,q->ae.statistics.digital_q8,
      *(const uint8_t *)(c->ae.wb.statistics+0x6e),0,ev};
    }
    const int tone_live=tone_re16_live_enabled();
    if(tone_live&&!q->ae.tail_reserved)
     original_tone_shadow_frame(&c->ae.tone_shadow,&q->ae,&r);
    packet.ae=r;
    size_t bytes=framed?sizeof(packet):sizeof(packet.ae);
    if(send_math(&c->channel,c->fd,r.sequence,&packet,bytes)!=(ssize_t)bytes)close_math_client(c);
    else if(!tone_live&&!q->ae.tail_reserved)
     original_tone_shadow_frame(&c->ae.tone_shadow,&q->ae,&r);
   }else close_math_client(c);
}
int main(int argc,char **argv){
 if(argc!=3||strlen(argv[1])>=100)return 64;front_mode=atoi(argv[2]);if(front_mode<0||front_mode>1)return 64;
 if(strcmp(argv[1],front_mode?"/data/vendor/camera/windows-awb-front.sock":"/data/vendor/camera/windows-awb-rear.sock")&&strncmp(argv[1],"/data/vendor/camera/talkman-awb-test-",37))return 64;
 setvbuf(stdout,NULL,_IONBF,0);
 if(initialize_math("/vendor/etc/camera/windows-iq-mapped.bin",front_mode?"/vendor/etc/camera/windows-front.dcc":"/vendor/etc/camera/windows-rear.dcc",front_mode?"/data/vendor/camera/windows-owner-front-parsed-nvm.bin":"/data/vendor/camera/windows-owner-parsed-nvm.bin"))return 65;
 struct math_client clients[8]={0};for(unsigned i=0;i<8;++i)clients[i].fd=-1;
 if(geteuid()==0&&(setgroups(0,NULL)||setgid(1006)||setuid(1006)))return 67;
 int server=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);if(server<0)return 68;
 struct sockaddr_un address={.sun_family=AF_UNIX};strcpy(address.sun_path,argv[1]);umask(0077);unlink(argv[1]);
 if(bind(server,(void *)&address,sizeof(address))||listen(server,8))return 69;
 printf("ORIGINAL_AWB_READY pid=%d front=%d owner_NVM=true hardware_access=false socket=%s\n",getpid(),front_mode,argv[1]);
 /* NOT 1:1 with Windows: raise only the per-frame 3A thread after loader init. */
 const char *sched_name=front_mode?"talkman-stock-awbd-front":"talkman-stock-awbd-rear";
 struct talkman_camsched_state camsched=TALKMAN_CAMSCHED_STATE_INIT;
 (void)talkman_camsched_apply(&camsched,TALKMAN_CAMSCHED_ROLE_3A,"TalkmanWindowsAWB",sched_name);
 union math_request *q=calloc(1,sizeof(*q));if(!q)return 71;
 for(;;){
  struct pollfd pollers[9]={{server,POLLIN,0}};for(unsigned i=0;i<8;++i)pollers[i+1]=(struct pollfd){clients[i].fd,POLLIN,0};
  if(poll(pollers,9,-1)<0){if(errno==EINTR)continue;return 70;}
  for(unsigned i=0;i<8;++i){struct math_client *c=clients+i;if(c->fd<0||!pollers[i+1].revents)continue;
   process_math_client(c,q);
  }
  if(pollers[0].revents&POLLIN){
   int client=accept4(server,NULL,NULL,SOCK_CLOEXEC);if(client<0){if(errno==EINTR)continue;return 70;}
   struct ucred peer;socklen_t length=sizeof(peer);int slot=-1;
   if(!getsockopt(client,SOL_SOCKET,SO_PEERCRED,&peer,&length)&&(peer.uid==0||peer.uid==1006))for(unsigned i=0;i<8;++i)if(clients[i].fd<0){slot=(int)i;break;}
   if(slot<0)close(client);else{clients[slot].fd=client;clients[slot].protocol=0;clients[slot].channel.legacy=!talkman_3a_enabled();
    (void)talkman_camsched_sync(&camsched,TALKMAN_CAMSCHED_ROLE_3A,"TalkmanWindowsAWB",sched_name);}
  }
 }
}
