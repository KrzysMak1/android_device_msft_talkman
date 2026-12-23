/* PRIVATE pinned native ISP/IFACE syscall adapter.
 * Event observation reads successful native outputs only; PIX phase=EPOCH0. Default/observe-only forward
 * the exact native call. Explicit diagnostic2 inserts one fixed0x424/28B READ
 * into a temporary header-only list, within that same native syscall/lock.
 * No extra writes, device opens, second ioctl, or replay after failure. */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include "../preview_diagnostics.h"
#include <android/log.h>
#include "vfe_frame_event_core.h"
#include "isp_diagpack.h"
#include "windows_la40_frame.h"
#include <dlfcn.h>
#include "../sensor_ack/dng_frame.h"
#include "../windows_arc/talkman_arc_win1to1.h"
#include "contrast_ioctl_observer.h"
#include "blacklevel_ioctl_observer.h"
static unsigned read_budget,log_budget,frame_log_budget;
static int bounded_ticket(unsigned *budget,unsigned limit){
 unsigned value=__atomic_load_n(budget,__ATOMIC_RELAXED);
 while(value<limit){if(__atomic_compare_exchange_n(budget,&value,value+1,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED))return 1;}
 return 0;
}
static void native_blacklevel_emit(const struct blacklevel_write *write, void *context)
{
    static unsigned reports[BLACKLEVEL_BLOCK_COUNT];
    if (!bounded_ticket(reports + write->block, 256))
        return;

    int fd = *(const int *)context;
    __android_log_print(4, "TalkmanISPBlack",
        "ISP_BLACK_WRITE block=%s fd=%d observedUs=%llu node=%u "
        "words=%08x/%08x/%08x/%08x lutFnv=%08x aggregate_return_only=true",
        write->block == BLACKLEVEL_BPC ? "BPC44" : "LINEAR40", fd,
        (unsigned long long)vfe_observe_now(), write->node,
        write->words[0], write->words[1], write->words[2], write->words[3],
        write->lut_hash);
}

static int native_call(int fd, unsigned long request, void *argument)
{
    int result = ioctl(fd, (int)request, argument);
    int saved = errno;
    if (request == VFE_NATIVE_LIST_REQUEST && result >= 0) {
        char value[PROP_VALUE_MAX] = {0};
        if (__system_property_get("persist.camera.talkman.winblack", value) == 1 &&
            value[0] == '1')
            blacklevel_extract_writes(argument, vfe_copy_memory,
                                      native_blacklevel_emit, &fd);
    }
    errno = saved;
    return result;
}
static int native_identity(int fd,struct vfe_fd_identity *out){
 struct stat st;if(fstat(fd,&st)||!S_ISCHR(st.st_mode))return 1;
 *out=(struct vfe_fd_identity){st.st_rdev,st.st_ino};return 0;
}
static int native_budget(void){return bounded_ticket(&read_budget,32);}
static void native_emit(const struct vfe_ioctl_record *r){
 if(!bounded_ticket(&log_budget,64))return;
 __android_log_print(4,"TalkmanISPReadback","ISP_CONFIG_OBSERVATION fd=%d device=%llu inode=%llu beforeUs=%llu nativeDoneUs=%llu nativeReturn=%d nativeErrno=%d node=%u flags=%u program=%08x/%08x/%08x/%08x/%08x/%08x/%08x readback=%08x/%08x/%08x/%08x/%08x/%08x/%08x physical_frame_bound=false aggregate_return_is_not_per_block_ACK=true read_values_returned_is_not_per_READ_returncode=true",r->fd,(unsigned long long)r->identity.device,(unsigned long long)r->identity.inode,(unsigned long long)r->before_us,(unsigned long long)r->native_done_us,r->native_return,r->native_errno,r->node_index,r->flags,r->registers[0],r->registers[1],r->registers[2],r->registers[3],r->registers[4],r->registers[5],r->registers[6],r->readback[0],r->readback[1],r->readback[2],r->readback[3],r->readback[4],r->readback[5],r->readback[6]);
}
static int native_frame_budget(void){return bounded_ticket(&frame_log_budget,256);}
static void native_frame_emit(const struct vfe_frame_event_record *r){
 const char *phase=r->kind==1?"request":r->kind==2?"reg_update_irq":"pixel_epoch0_irq";
 __android_log_print(4,"TalkmanISPFrame","ISP_FRAME_EVENT kind=%u phase=%s fd=%d device=%llu inode=%llu beforeUs=%llu doneUs=%llu nativeReturn=%d nativeErrno=%d eventType=%08x kernelFrame=%u source=%u queueSequence=%u pending=%u kernelMonoUs=%llu physical_frame_bound=false kernel_irq_frame_is_not_Camera2_request=true source4_means_all_interfaces=true",r->kind,phase,r->fd,(unsigned long long)r->identity.device,(unsigned long long)r->identity.inode,(unsigned long long)r->before_us,(unsigned long long)r->done_us,r->native_return,r->native_errno,r->event_type,r->kernel_frame,r->source,r->queue_sequence,r->pending,(unsigned long long)r->kernel_mono_us);
}
static void native_colour_emit(int fd, const void *argument, int result)
{
    static unsigned scans, reports[TALKMAN_COLOUR_WRITE_COUNT];
    static const char *const names[TALKMAN_COLOUR_WRITE_COUNT] = {
        [TALKMAN_COLOUR_LA_DMI] = "LA_DMI",
        [TALKMAN_COLOUR_LA_BANK] = "LA_BANK",
        [TALKMAN_COLOUR_WB] = "WB40",
        [TALKMAN_COLOUR_CC] = "CC40",
        [TALKMAN_COLOUR_SCE] = "SCE40",
        [TALKMAN_COLOUR_CE] = "CE40",
        [TALKMAN_COLOUR_CS] = "CS40",
        [TALKMAN_COLOUR_GAMMA_G] = "GAMMA_G",
        [TALKMAN_COLOUR_GAMMA_B] = "GAMMA_B",
        [TALKMAN_COLOUR_GAMMA_R] = "GAMMA_R",
        [TALKMAN_COLOUR_GAMMA_BANK] = "GAMMA_BANK",
    };
    if (!bounded_ticket(&scans, 900))
        return;

    struct contrast_observation writes[TALKMAN_COLOUR_WRITE_COUNT] = {0};
    contrast_extract_writes(argument, writes, vfe_copy_memory);
    uint64_t now = vfe_observe_now();
    for (unsigned i = 0; i < TALKMAN_COLOUR_WRITE_COUNT; ++i) {
        const struct contrast_observation *write = writes + i;
        if (!write->count || !bounded_ticket(reports + i, 64))
            continue;
        __android_log_print(4, "TalkmanISPColour",
            "ISP_COLOUR_WRITE block=%s fd=%d observedUs=%llu result=%d node=%u "
            "count=%u bytes=%u bank=%u selectorBytes=%u fnv=%08x first=%08x "
            "middle=%08x last=%08x physical_frame_bound=false aggregate_return_only=true",
            names[i], fd, (unsigned long long)now, result, write->node,
            write->count, write->bytes, write->bank, write->selector_bytes,
            write->fnv, write->first, write->middle, write->last);
        const uint32_t *w = write->colour_words;
        if (i == TALKMAN_COLOUR_WB)
            __android_log_print(4, "TalkmanISPColour",
                "ISP_COLOUR_WB fd=%d observedUs=%llu node=%u words=%08x/%08x",
                fd, (unsigned long long)now, write->node, w[0], w[1]);
        if (i == TALKMAN_COLOUR_CC)
            __android_log_print(4, "TalkmanISPColour",
                "ISP_COLOUR_CC fd=%d observedUs=%llu node=%u "
                "coeff=%03x/%03x/%03x/%03x/%03x/%03x/%03x/%03x/%03x "
                "offset=%03x/%03x/%03x q=%u",
                fd, (unsigned long long)now, write->node,
                w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8],
                w[9], w[10], w[11], w[12]);
    }
}
static int forward_isp_base(int fd,unsigned long request,void *argument){
 int saved=errno;char value[PROP_VALUE_MAX]={0};unsigned mode=0;
 const int diagnostic_request = request==VFE_NATIVE_LIST_REQUEST ||
     request==VFE_EVENT_DEQUEUE_REQUEST || request==VFE_REGISTER_UPDATE_REQUEST;
 /* Only bypass the observation layer. The caller has already prepared
  * effective_arg, including any active colour/contrast register updates. */
 if(diagnostic_request&&talkman_preview_quiet())return ioctl(fd,(int)request,argument);
 if(diagnostic_request){
  __system_property_get("persist.camera.talkman.ispackdiag",value);
  if(!value[1]&&(value[0]=='1'||value[0]=='2'))mode=value[0]-'0';
 }
 errno=saved;
 if(request==VFE_EVENT_DEQUEUE_REQUEST||request==VFE_REGISTER_UPDATE_REQUEST)return vfe_observe_frame_event(fd,request,argument,mode,native_call,native_identity,native_frame_budget,native_frame_emit);
 int result=vfe_observe_ioctl_atomic(fd,request,argument,mode,native_call,native_identity,native_budget,native_emit);
 saved=errno;
 if(request==VFE_NATIVE_LIST_REQUEST&&result>=0){
  char colour[PROP_VALUE_MAX]={0};
  __system_property_get("persist.camera.talkman.wincolourdiag",colour);
  if(colour[0]=='1'&&!colour[1])native_colour_emit(fd,argument,result);
 }
 errno=saved;return result;
}

/* Capture even with quietpreview. Observe the already returned kernel
 * payload, without consuming diagnostic tickets or issuing another ioctl. */
static int forward_isp_ioctl(int fd,unsigned long request,void *argument){
 const int diag=argument&&tkd_enabled();
 /* W13b re16.diagpack: the register/DMI lists exactly as they go to the driver. */
 if(diag&&(request==VFE_NATIVE_LIST_REQUEST||request==WINSRGB_SINGLE_REQUEST))
  tkd_isp_list(fd,argument,request==VFE_NATIVE_LIST_REQUEST);
 int result=forward_isp_base(fd,request,argument);
 if(result||request!=VFE_EVENT_DEQUEUE_REQUEST||!argument)return result;
 if(diag)tkd_isp_event(argument);
 int saved=errno;
 char value[PROP_VALUE_MAX]={0};
 const int framed=re16_frame_la_on()&&__system_property_get(TALKMAN_RE16_LA40_PROP,value)==1&&value[0]=='1';
 const int dng=__system_property_get(DNG_FRAME_PROP,value)==1&&value[0]=='1'&&
    __system_property_get("persist.vendor.camera.talkman.re16.dngwin",value)==1&&value[0]=='1';
 const int win1to1=__system_property_get(ARC_WIN1TO1_PROP,value)==1&&value[0]=='1';
 if(dng||framed||win1to1){
  struct vfe_event32 event;
  memcpy(&event,argument,sizeof event);
  if(event.type==VFE_KERNEL_PIX_EPOCH0&&!event.id){
   struct vfe_event_payload32 p;
   memcpy(&p,event.payload,sizeof p);
   uint64_t us=(uint64_t)p.mono_sec*1000000u+p.mono_usec;
   if(p.frame&&p.mono_sec>=0&&p.mono_usec>=0&&p.mono_usec<1000000&&us&&us<=vfe_observe_now()){
    if(framed)re16_pix_stamp(fd,p.frame,us,NULL);
    void *lib=(dng||win1to1)?dlopen("libtalkman_sensor_ack.so",RTLD_NOW|RTLD_NOLOAD):NULL;
    if(lib){
     void (*emit)(uint32_t,uint64_t)=dlsym(lib,"talkman_dng_pix_v1");
     if(emit)emit(p.frame,us);
     dlclose(lib);
    }
   }
  }
 }
 errno=saved;
 return result;
}
#include "../windows_lsc/winsrgb_diag.h"
#include "winsrgb_ioctl_diag.h"
#include "isp_re16_ioctl.h"
uint32_t talkman_bpc44_session(void);
int talkman_bpc44_mode(void);

struct winsrgb_ioctl_trace {
 uint64_t before_us, done_us;
 struct vfe_fd_identity identity;
 unsigned sequence;
 int fd, list, status, native_errno;
};

static void winsrgb_emit_write(const struct winsrgb_write *write, void *ctx)
{
 static unsigned reports;
 if(!bounded_ticket(&reports,512))return;
 const struct winsrgb_ioctl_trace *trace=ctx;
 char words[WINSRGB_MAX_WORDS*9]={0};
 for(unsigned i=0;i<write->words;++i){
  const unsigned pos=i?i*9-1:0;
  snprintf(words+pos,sizeof(words)-pos,"%s%08x",i?"/":"",write->values[i]);
 }
 __android_log_print(4,"TalkmanISPSrgb",
     "WIN_SRGB_IOCTL sequence=%u fd=%d device=%llu inode=%llu beforeUs=%llu doneUs=%llu "
     "list=%d status=%d errno=%d node=%u command=%u type=%u offset=%03x mask=%08x words=%s",
     trace->sequence,trace->fd,(unsigned long long)trace->identity.device,
     (unsigned long long)trace->identity.inode,(unsigned long long)trace->before_us,
     (unsigned long long)trace->done_us,trace->list,trace->status,trace->native_errno,
     write->node,write->command,write->type,write->offset,write->mask,words);
}

__attribute__((visibility("default")))
int talkman_isp_ioctl(int fd,unsigned long request,void *argument)
{
 static unsigned scans, incomplete;
 int entry_errno=errno;
 void *effective_arg=argument;
 struct re16_ioctl_plan *re16_plan=NULL;
 struct re16_single_modcfg re16_single={0};
 if(request==VFE_NATIVE_LIST_REQUEST||request==WINSRGB_SINGLE_REQUEST){
  int vib_on=re16_ioctl_prop_on(TALKMAN_RE16_VIBRANCE_PROP)&&
      !re16_ioctl_prop_on("persist.vendor.camera.talkman.re16.yboost");
  int srgb_on=re16_ioctl_prop_on(TALKMAN_RE16_SRGB_PROP);
  int la40_on=re16_ioctl_prop_on(TALKMAN_RE16_LA40_PROP);
  int ltmwin_on=re16_ioctl_prop_on(TALKMAN_LTMWIN_PROP);
  int ltmhw_on=!ltmwin_on && re16_ioctl_prop_on(TALKMAN_RE16_LTMHW_PROP);
  int abfoff_on=re16_ioctl_prop_on(TALKMAN_ABFOFF_PROP);
  int chromaoff_on=re16_ioctl_prop_on(TALKMAN_CHROMAOFF_PROP);
  int bpc_prop_mode=request==VFE_NATIVE_LIST_REQUEST ? re16_ioctl_bpc_mode() : 0;
  uint32_t bpc_session=bpc_prop_mode ? talkman_bpc44_session() : 0u;
  int bpc_active_mode=bpc_session ? talkman_bpc44_mode() : 0;
  if(bpc_active_mode!=bpc_prop_mode){bpc_session=0u;bpc_active_mode=0;}
  int need_list=bpc_session||vib_on||srgb_on||la40_on||ltmhw_on||abfoff_on||chromaoff_on||
                __atomic_load_n(&re16_sce40_active,__ATOMIC_RELAXED)||
                __atomic_load_n(&re16_la40_active,__ATOMIC_RELAXED);
  if(request==VFE_NATIVE_LIST_REQUEST&&need_list&&argument){
   re16_plan=calloc(1,sizeof(*re16_plan));
   if(re16_plan){
    re16_plan->fd=fd;
    if(!re16_copy_list(argument,re16_plan)){
     if(bpc_session&&bpc_active_mode==1)re16_prepare_bpc44(re16_plan,bpc_session);
     else if(bpc_session&&bpc_active_mode==2)re16_prepare_bpc44_dyn(re16_plan,bpc_session);
     re16_prepare_list_patches(re16_plan,vfe_observe_now(),vib_on,srgb_on,la40_on,ltmhw_on);
     re16_prepare_n1_list(re16_plan,abfoff_on,chromaoff_on,vib_on);
     if(re16_plan->modified)effective_arg=(void *)re16_plan->nodes;
    }
    if(!re16_plan->modified){free(re16_plan);re16_plan=NULL;}
   }
  }else if(request==WINSRGB_SINGLE_REQUEST&&(vib_on||la40_on||abfoff_on||chromaoff_on)&&argument){
   uint32_t bits=(vib_on?TALKMAN_VFE44_MODCFG_SCE_BIT:0u)|
                 (la40_on&&!re16_frame_la_on()?TALKMAN_VFE44_MODCFG_LA_BIT:0u);
   int abf_hit=0,csmce_hit=0,sce_hit=0;
   if(re16_prepare_single_modcfg_n1(argument,bits,abfoff_on,chromaoff_on,vib_on,
                                    &re16_single,&abf_hit,&csmce_hit,&sce_hit)){
    effective_arg=&re16_single.cfg;
    if(abf_hit){
     static unsigned abf_single_logs;
     unsigned n=__atomic_fetch_add(&abf_single_logs,1u,__ATOMIC_RELAXED);
     if(n<16u||n%240u==0u)
      __android_log_print(4,"TalkmanISPTuning","RE16_ABFOFF_SINGLE fd=%d reg=440 mask=8 val=0",fd);
    }
    if(csmce_hit||sce_hit){
     static unsigned chroma_single_logs;
     unsigned n=__atomic_fetch_add(&chroma_single_logs,1u,__ATOMIC_RELAXED);
     if(n<16u||n%240u==0u)
      __android_log_print(4,"TalkmanISPTuning","RE16_CHROMAOFF_SINGLE fd=%d csmce=%d sce=%d vib=%d",fd,csmce_hit,sce_hit,vib_on);
    }
   }
  }
 }
 if((request!=VFE_NATIVE_LIST_REQUEST&&request!=WINSRGB_SINGLE_REQUEST)||!winsrgb_enabled()||
    talkman_preview_quiet()||!bounded_ticket(&scans,2400)){
  errno=entry_errno;
  int res=forward_isp_ioctl(fd,request,effective_arg);
  int saved_err=errno;
  if(re16_plan){re16_post_list_log(fd,res,re16_plan);free(re16_plan);}
  errno=saved_err;
  return res;
 }
 struct winsrgb_ioctl_trace trace={
  .fd=fd,.list=request==VFE_NATIVE_LIST_REQUEST,
 };
 static unsigned sequence;
 trace.sequence=__atomic_add_fetch(&sequence,1,__ATOMIC_RELAXED);
 int known=!native_identity(fd,&trace.identity);
 trace.before_us=vfe_observe_now();
 errno=entry_errno;
 int result=forward_isp_ioctl(fd,request,effective_arg);
 int saved=errno;
 if(re16_plan){re16_post_list_log(fd,result,re16_plan);}
 trace.done_us=vfe_observe_now();
 trace.status=result;
 trace.native_errno=result<0?saved:0;
 struct vfe_fd_identity after;
 if(known&&!native_identity(fd,&after)&&after.device==trace.identity.device&&
    after.inode==trace.identity.inode&&
    winsrgb_scan_ioctl(effective_arg,trace.list,vfe_copy_memory,winsrgb_emit_write,&trace)&&
    bounded_ticket(&incomplete,24))
  __android_log_print(4,"TalkmanISPSrgb",
      "WIN_SRGB_IOCTL_INCOMPLETE sequence=%u fd=%d list=%d status=%d",
      trace.sequence,fd,trace.list,result);
 if(re16_plan)free(re16_plan);
 errno=saved;
 return result;
}
