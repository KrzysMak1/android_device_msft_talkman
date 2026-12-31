#ifndef TALKMAN_ORIGINAL_AEC_ENGINE_H
#define TALKMAN_ORIGINAL_AEC_ENGINE_H
#include "front_face.h"
#include "touch_roi.h"
#include "rear_still.h"
#include "aec_antiband.h"
#include <fcntl.h>
#include <time.h>
#include <sys/system_properties.h>
#include "physical_timing.h"
#include "original_tone_shadow.h"
#include "micopt_share.h"
#include "micopt_frame.h"
#include "fnf_stats.h"
/* Run the unchanged ordinary BG/BHIST Windows frame dispatcher. Each client
 * owns its actual original objects; no camera/device entry point is called. */
struct original_aec_engine {
 struct original_awb_engine wb;
 uintptr_t aec,config,results,commands,caps,hardware;
 struct talkman_aec_limits limits;
 uint32_t factory_iso,configured;
 int construct_error; /* sticky raw constructor failure until client release */
 int run3a,run_awb_controls,logged_awb_controls;
 unsigned face_active,video;
 uint32_t saved_still_us;
 struct talkman_awb_reply held_wb;
 unsigned touch_owned; /* only a latch established by our valid touch call */
 struct talkman_antiband antiband;uint32_t antiband_logged;
 struct tone_shadow *tone_shadow;
 /* Windows Nips3A bracketing (CNips3A::Run3A tail): frame info object, applied
  * TMultiframeMode (1 = OFF as after the original constructor). */
 uintptr_t frameinfo;uint32_t bracket_mode,bracket_frames;uint8_t *bracket_tuning;
 /* E5 LUKA 19: CNips3AMICOPTAdapter (CNips3A+0x34) and its publisher, only with re16.la40=1. */
 uintptr_t micopt;int micopt_failed;unsigned micopt_runs;struct talkman_micopt_writer micopt_writer;
 /* B03: analyzer metrics of the last frame for the FnF query (fnf_stats.h). */
 uint32_t fnf_frame;int fnf_ok;int32_t fnf_values[4];
};
static uint32_t ae_u32(uintptr_t p,unsigned o){uint32_t v;memcpy(&v,(void *)(p+o),4);return v;}
static void ae_w32(uintptr_t p,unsigned o,uint32_t v){memcpy((void *)(p+o),&v,4);}
static uint16_t ae_u16(uintptr_t p,unsigned o){uint16_t v;memcpy(&v,(void *)(p+o),2);return v;}
static void ae_w8(uintptr_t p,unsigned o,uint8_t v){memcpy((void *)(p+o),&v,1);}
static void original_aec_release(struct original_aec_engine *e){
 free(e->tone_shadow);e->tone_shadow=NULL;
 /* Verified scalar deleting destructors, flags0: destroy inner allocations
  * without freeing the outer pool object. Never infer a vtable ABI at runtime. */
 if(e->aec){FN(f3,0x488778)(e->aec,0,0);pool_free((void *)e->aec);}
 if(e->results){FN(f3,0x48e9b4)(e->results,0,0);pool_free((void *)e->results);}
 if(e->config){FN(f3,0x44047c)(e->config,0,0);pool_free((void *)e->config);}
 if(e->configured&&e->wb.settings){FN(f3,0x48bf5c)(e->wb.settings,0,0);memset((void *)e->wb.settings,0,0x3ac);FN(f1,0x48c71c)(e->wb.settings);}
 /* MICOPT adapter: scalar deleting destructor vtable[0]=0x49ab4c (vtable 0x5ea208), flags 0, then pool free. */
 if(e->micopt){FN(f3,0x49ab4c)(e->micopt,0,0);pool_free((void *)e->micopt);}e->micopt=0;e->micopt_failed=0;
 free((void *)e->commands);free((void *)e->caps);free((void *)e->hardware);if(e->frameinfo)pool_free((void *)e->frameinfo);e->frameinfo=0;free(e->bracket_tuning);e->bracket_tuning=NULL;
 e->aec=e->results=e->config=e->commands=e->caps=e->hardware=0;e->configured=0;e->face_active=0;
 e->antiband=(struct talkman_antiband){0};e->antiband_logged=0;
 e->touch_owned=0;
 e->construct_error=0;
}
static int original_run3a_enabled(void){
 char value[PROP_VALUE_MAX]={0};
 __system_property_get("persist.camera.talkman.run3aglue",value);
 return !(value[0]=='0'&&!value[1]);
}
static int original_re16_aec_awb_enabled(void){
 char value[PROP_VALUE_MAX]={0};
 __system_property_get("persist.vendor.camera.talkman.re16.aecawb",value);
 return value[0]=='1'&&!value[1];
}
static int original_bracketing_enabled(void){char v[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.bracketing",v);return v[0]=='1';}
static int original_aec_limits_valid(const struct talkman_aec_limits *l){
 if(l->version!=1||l->profile>1||!l->min_exposure_us||l->min_exposure_us>l->max_exposure_us||
    l->max_exposure_us>1000000u||l->max_analog_q8!=(l->profile?4096u:2048u)||
    l->max_digital_q8<256||l->max_digital_q8>4057||l->max_total_q8<256||l->max_total_q8>32456||
    l->min_fps_q8<256||l->min_fps_q8>l->max_fps_q8||l->max_fps_q8>120u*256u)return 0;
 return talkman_timing_mode_valid(l->profile,l->line_length,l->vt_clock,l->nominal_fll);
}
static int original_aec_construct(struct original_aec_engine *e,const struct talkman_aec_limits *l){
 if(!original_aec_limits_valid(l)||l->profile!=(unsigned)front_mode)return 1;
 if(e->wb.tuning){if(original_awb_reset(&e->wb))return 1;}
 else if(original_awb_construct(&e->wb))return 1;
 uintptr_t t=e->wb.tuning,s=e->wb.settings;
 /* The full original parser's named iBaseISO field: block6/component478,
  * serializer461aec, typed u16 load461bfc/+1e. Not raw AF block21. */
 uintptr_t iq=tuning_iq;uint32_t iso=ae_u16(iq,0x496);
 if(iso!=(front_mode?110u:80u))return 2;e->factory_iso=iso;
 e->caps=(uintptr_t)calloc(1,32);e->hardware=(uintptr_t)calloc(1,0x600);
 e->commands=(uintptr_t)calloc(1,0xf8);if(!e->caps||!e->hardware||!e->commands)return 3;
 uint32_t *cap=(void *)e->caps;cap[1]=l->min_exposure_us;cap[2]=l->max_exposure_us;
 uint16_t *cg=(void *)(e->caps+12);cg[0]=256;cg[1]=l->max_analog_q8;cg[2]=256;cg[3]=l->max_digital_q8;
 cap[7]=iso;
 /* Invariant factory HW fields read by48bf84 and48ec0c, proved for all6
  * original supported platforms. Other HW fields are not consumed here. */
 uint32_t dg_bits=0x407f5c29u;memcpy((void *)(e->hardware+0x14),&dg_bits,4);
 if(FN(awb_f8,0x48bf84)(s,e->caps,e->caps,e->caps,ae_u32(t,0x4f4),e->hardware,t+4,0))return 4;
 e->configured=1;
 e->aec=FN(f3,0x488524)(t+4,iso,0);if(!e->aec)return 5;
 e->config=FN(f1,0x495e10)(*(uint8_t *)(t+0x1f8));if(!e->config)return 6;
 uint32_t cfg[16]={0};((uint16_t *)cfg)[6]=64;((uint16_t *)cfg)[7]=48;
 e->results=FN(f3,0x48e878)(e->caps,(uintptr_t)cfg,e->hardware);if(!e->results)return 7;
 /* CBracketing ctor exactly as CNips3A init451f52/499aa4: (this, results, settings,
  * AEC+0x120, AEC+0x258, AEC+0x194, frame info object). */
 e->frameinfo=(uintptr_t)pool_alloc(0x200,0x14,0x33414e);if(!e->frameinfo)return 9;
 memset((void *)e->frameinfo,0,0x14);ae_w32(e->frameinfo,0,0x5e9454);{uint16_t v=*(uint8_t *)(t+0x1fa);memcpy((void *)(e->frameinfo+4),&v,2);}
 {uint16_t v=0xffff;memcpy((void *)(e->frameinfo+0x10),&v,2);}
 FN(awb_f8,0x499be0)(e->commands,e->results,s,e->aec+0x120,e->aec+0x258,e->aec+0x194,e->frameinfo,0);
 e->bracket_mode=1;
 if(original_bracketing_enabled()){
  /* 499aa4: CBracketingProcedure_AEC::New -> +0x6c, tuning stash pool -> +0x84,
   * filled with the factory FE9D settings (Nips3A.Bracketing.*) via ImportBinary. */
  uintptr_t proc=FN(f0,0x4be638)(),pool=FN(f0,0x45a040)();if(!proc||!pool)return 10;
  ae_w32(e->commands,0x6c,proc);ae_w32(e->commands,0x84,pool);
  FILE *f=fopen(front_mode?"/vendor/etc/camera/windows-factory-front.bin":"/vendor/etc/camera/windows-factory-rear.bin","rb");long n=0;
  if(f&&!fseek(f,0,SEEK_END)&&(n=ftell(f))>0&&n<1000000&&!fseek(f,0,SEEK_SET)&&(e->bracket_tuning=malloc(n))&&fread(e->bracket_tuning,n,1,f)==1){
   uint32_t st=FN(f5,ae_u32(ae_u32(pool,0),0x60))(pool,(uintptr_t)e->bracket_tuning,(uintptr_t)n,0,0);
   fprintf(stderr,"ORIGINAL_BRACKETING_TUNING import=%#x bytes=%ld\n",st,n);
  }
  if(f)fclose(f);
 }
 /* Actual Android maximum total gain constrains the original ISO limiter;
  * this preserves the original physical AG/DG ranges and factory ISP cap. */
 int32_t bounds[5]={0,-1,-1,-1,(int32_t)((uint64_t)iso*l->max_total_q8/256u)};
 if(FN(f3,0x48e490)(s,(uintptr_t)bounds,0))return 8;
 FN(f3,0x48cc5c)(s,0,0);e->limits=*l;e->run3a=original_run3a_enabled();
 char control_prop[PROP_VALUE_MAX]={0};
 __system_property_get("persist.vendor.camera.talkman.re16.aecawbctl",control_prop);
 e->run_awb_controls=control_prop[0]=='1'&&!control_prop[1];
 e->logged_awb_controls=0;
 e->wb.re16_controls=original_re16_aec_awb_enabled();
 if(!e->run_awb_controls)
 __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAEC",
  "RE16_AEC_AWB_CONTROLS profile=%d enabled=%d control0=%u control1=%u aperture=profile-tuning",
  front_mode,e->wb.re16_controls,e->wb.re16_controls?0u:1u,e->wb.re16_controls?1u:0u);
 e->configured=1;return 0;
}
/* NokiaElfsPlugIn::EnableAutomaticAECBracketing53e550 for mode 0 (Auto) and 1 (OFF),
 * Windows MFT arguments: TAECBracketingMode 1, ints -1 (the constructor defaults). */
static int original_bracketing_set_mode(struct original_aec_engine *e,uint32_t mode){
 uintptr_t b=e->commands,p=ae_u32(b,0x6c);int status=0;if(!p)return 1;
 if(mode==1){FN(f1,0x44b97c)(b+0x20);status=(int)FN(f1,0x44bf6c)(b+0xc);
  if(!status){ae_w32(p,4,0);ae_w32(b,0x28,0);ae_w32(p,8,1);ae_w32(p,0xc,1);ae_w32(p,0x10,0);ae_w32(p,0x14,0);ae_w32(b,0x24,0);}
  ae_w32(b,0x88,1);}
 /* 53e5b6: Auto (0) and "Rich Capture on" (10) both let 0x49a50c build the procedure for the decided scene. */
 else if(mode==0||mode==10)status=(int)FN(f1,0x49a50c)(b);
 /* 53e5c2: explicit mode -> CBracketingProcedure_AEC config4bf360(proc, ctx, pool, mode, int, bracketing mode, int) */
 else if(mode>=2&&mode<=9)status=(int)FN(awb_f8,0x4bf360)(p,b+0xc,ae_u32(b,0x84),mode,0xffffffffu,1,0xffffffffu,0);
 else return 2;
 if(status)return 3;
 ae_w32(b,0x78,1);ae_w32(b,0x7c,0xffffffffu);ae_w32(b,0x80,0xffffffffu);ae_w32(b,0x88,mode);ae_w32(b,0xa4,mode);
 FN(f3,ae_u32(ae_u32(p,0),8))(p,b,b+0xc);FN(f1,0x49a3e4)(b);e->bracket_mode=mode;return 0;
}
/* CNips3A::Run3A tail452c3c..452cc8 after AE: frame info, decision, procedures. */
static void original_bracketing_frame(struct original_aec_engine *e){
 uintptr_t b=e->commands,d=e->config,s=e->wb.settings,st=e->wb.statistics,r=e->results,fi=e->frameinfo;
 ae_w32(fi,8,ae_u32(d,0x3c));ae_w32(fi,0xc,ae_u32(s,0x350));{uint16_t v=(uint16_t)ae_u32(FN(f1,0x4943e8)(st),0x44);memcpy((void *)(fi+0x10),&v,2);}
 ae_w8(r,0x2b,(uint8_t)FN(f1,0x490408)(fi));
 uint32_t stage=ae_u32(d,0x3c);if(stage>4)return;
 FN(f3,0x499d00)(b,stage,e->aec+0x31c);
 uint32_t m=ae_u32(b,0x88);if((m==0||m==10)&&FN(f1,0x49a50c)(b))return;
 for(unsigned i=0;i<3;i++){uintptr_t p=ae_u32(b,0x6c+4*i);if(p)FN(f3,ae_u32(ae_u32(p,0),8))(p,b,b+0xc);}
 FN(f1,0x49a3e4)(b);
}
/* Raw original state for the camera app: CBracketing (0xf8) and its AEC procedure. */
struct talkman_bracketing_live{uint32_t magic,version,profile,frame,mode,scene,state,seq;uint64_t time_us;uint8_t bracketing[0xf8],procedure[0x44],aec_bracketing[0xa68],ctx_a[0x100],ctx_b[0x370];};
static void original_bracketing_publish(struct original_aec_engine *e,uint32_t frame){
 static uint32_t seq;struct talkman_bracketing_live l;memset(&l,0,sizeof l);uintptr_t b=e->commands,p=ae_u32(b,0x6c);
 l.magic=0x4b524254;l.version=2;l.profile=front_mode;l.frame=frame;l.mode=ae_u32(b,0x88);l.scene=ae_u32(b,0x8c);l.state=ae_u32(b,0x14);l.seq=++seq;
 struct timespec ts;clock_gettime(CLOCK_MONOTONIC,&ts);l.time_us=(uint64_t)ts.tv_sec*1000000u+ts.tv_nsec/1000;
 memcpy(l.bracketing,(void *)b,0xf8);if(p)memcpy(l.procedure,(void *)p,0x44);
 /* Run3A452ce6: the AEC bracketing results Windows hands out = *(AEC+8)+0x6a4, 0xa68 bytes */
 memcpy(l.aec_bracketing,(void *)(ae_u32(e->aec,8)+0x6a4),0xa68);
 {uintptr_t x=ae_u32(b,0x1c),y=ae_u32(b,0x30);if(x)memcpy(l.ctx_a,(void *)x,0x100);if(y)memcpy(l.ctx_b,(void *)y,0x370);}
 const char *path=front_mode?"/data/vendor/camera/windows-bracketing-front.bin":"/data/vendor/camera/windows-bracketing-rear.bin";
 int fd=open(path,O_WRONLY|O_CREAT|O_CLOEXEC,0640);if(fd>=0){if(pwrite(fd,&l,sizeof l,0)!=(ssize_t)sizeof l){}close(fd);}
}
/* re16.richon: accept TMultiframeMode 10, what the Windows MFT requests for Rich Capture "On"
 * (LumiaDeviceMFT 0x100262f8). 0x499d00 then takes HDR without the contrast test, and LowLight
 * (scene 7) in the dark when LowLightFusion declines. */
static int original_re16_richon_enabled(void){
 char value[PROP_VALUE_MAX]={0};
 __system_property_get("persist.vendor.camera.talkman.re16.richon",value);
 return value[0]=='1'&&!value[1];
}
/* Requested TMultiframeMode written by talkman-icarosd for the camera app: "0" Auto, 2..9 explicit,
 * 10 only with re16.richon, else OFF. */
static uint32_t original_bracketing_requested(void){
 char v[8]={0};int fd=open("/data/vendor/camera/windows-bracketing-mode",O_RDONLY|O_CLOEXEC);if(fd<0)return 1;
 ssize_t n=read(fd,v,sizeof v-1);close(fd);if(n<=0)return 1;unsigned m=(unsigned)atoi(v);
 if(m==10&&original_re16_richon_enabled())return 10;
 return m<=9?m:1;
}
/* re16.antiband and the country, read on every AE pass so that they can change during a stream. */
static void original_antiband_frame(struct original_aec_engine *e){
 char value[PROP_VALUE_MAX]={0},network[PROP_VALUE_MAX]={0},sim[PROP_VALUE_MAX]={0};
 __system_property_get(TALKMAN_ANTIBAND_PROPERTY,value);
 if(!*value){
  __system_property_get("gsm.operator.numeric",network);
  __system_property_get("gsm.sim.operator.numeric",sim);
 }
 const uint32_t mode=talkman_antiband_mode(value,network,sim);
 talkman_antiband_apply(&e->antiband,(uint8_t *)e->wb.settings,mode);
 if(mode!=e->antiband_logged){
  e->antiband_logged=mode;
  __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAEC","RE16_ANTIBAND profile=%d mode=%u",front_mode,mode);
 }
}
typedef uintptr_t (*ae_f2)(uintptr_t,uintptr_t);
static int original_re16_la40_enabled(void){
 char value[PROP_VALUE_MAX]={0};
 __system_property_get("persist.vendor.camera.talkman.re16.la40",value);
 return value[0]=='1'&&!value[1];
}
/* CNips3A::Run3A 0x452942..0x4529ba: the MICOPT stage runs when config+0xa9 is set and the 3A stage is not 5:
 *   4953ec(stats,results,stage); si=494590(stats); ci=48d6c0(settings); ri=48ed8c(results,ci);
 *   49aca0(micopt, si, ci, ri, config+0x34);  results+0xb40 = u16(micopt+0x30).
 * Its output is the 256-byte ContrastLUTY at *(results+0x1a74) (count results+0x1a6c=256, bits +0x1a70=8), the
 * input of 0x48f1b8. Slot 0x2e8 reads a separate CCameraSettings buffer. The CNips3A bookkeeping after
 * the call (config+0x9c/+0x80, 0x4960f0) is NOT replayed: this engine's AE schedule stays bit-identical.
 * Run before the AE block like Run3A does. Unicorn: tests/micopt-oracle.py (rear LUT = identity, front shaped). */
static void original_micopt_frame(struct original_aec_engine *e,const struct talkman_aec_request *q,
 struct talkman_micopt_lut *frame_lut){
 uintptr_t d=e->config,r=e->results,s=e->wb.settings,st=e->wb.statistics;
 if(e->micopt_failed||!*(uint8_t *)(d+0xa9)||ae_u32(d,0x4c)==5)return;
 if(!e->micopt){
  e->micopt=FN(f1,0x49aab4)(e->wb.tuning+4);
  if(!e->micopt){e->micopt_failed=1;
   __android_log_print(ANDROID_LOG_WARN,"TalkmanWindowsAEC","RE16_MICOPT profile=%d create=failed",front_mode);return;}
 }
 FN(f3,0x4953ec)(st,r,ae_u32(d,0x3c));
 uintptr_t stats_in=FN(f1,0x494590)(st),set_in=FN(f1,0x48d6c0)(s),res_in=(uintptr_t)FN(ae_f2,0x48ed8c)(r,set_in);
 FN(f5,0x49aca0)(e->micopt,stats_in,set_in,res_in,d+0x34);
 {uint16_t v=ae_u16(e->micopt,0x30);memcpy((void *)(r+0xb40),&v,2);}
 uintptr_t lut=ae_u32(r,0x1a74);
 if(!lut||ae_u32(r,0x1a6c)!=256||ae_u32(r,0x1a70)!=8)return;
 char mode[PROP_VALUE_MAX]={0};
 if(__system_property_get(TALKMAN_LA40_FRAME_PROP,mode)==1&&mode[0]=='1'){
  if(frame_lut&&!q->tail_reserved&&!q->locked){
   memcpy(frame_lut->bytes,(const void *)lut,sizeof(frame_lut->bytes));
   frame_lut->present=1;
  }
  return; /* including the separate still solver */
 }
 if(frame_lut)return; /* property changed in flight */
 struct timespec ts;if(clock_gettime(CLOCK_MONOTONIC,&ts))return;
 uint64_t now=(uint64_t)ts.tv_sec*1000000u+(uint64_t)ts.tv_nsec/1000u;
 uint8_t bytes[256];memcpy(bytes,(void *)lut,256);
 int rc=talkman_micopt_publish(&e->micopt_writer,front_mode?TALKMAN_MICOPT_PATH_FRONT:TALKMAN_MICOPT_PATH_REAR,
                               (unsigned)front_mode,q->statistics.frame,now,bytes);
 if(e->micopt_runs++<8||(rc<0&&e->micopt_runs%300==0))
  __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAEC",
   "RE16_MICOPT profile=%d frame=%u identity=%d publish=%d lut16=%u/%u/%u/%u/%u/%u/%u/%u gainScale=%u",front_mode,
   q->statistics.frame,talkman_micopt_is_identity(bytes),rc,bytes[16],bytes[32],bytes[64],bytes[96],bytes[128],
   bytes[160],bytes[192],bytes[224],ae_u16(e->micopt,0x30));
}
static int original_touch_enabled(void){
 char touch[PROP_VALUE_MAX]={0},face[PROP_VALUE_MAX]={0},mode[PROP_VALUE_MAX]={0};
 const int touch_len=__system_property_get(TALKMAN_TOUCH_PROP,touch);
 const int face_len=__system_property_get(TALKMAN_TOUCH_FACE3A_PROP,face);
 const int mode_len=__system_property_get("persist.camera.talkman.windowsae",mode);
 return mode_len==1&&(mode[0]=='1'||mode[0]=='2')&&talkman_touch_gate(touch_len,touch[0],face_len,face[0]);
}
static int original_aec_frame(struct original_aec_engine *e,const struct talkman_aec_request *q,struct talkman_aec_reply *reply,uint8_t *gamma_descriptor,
 struct talkman_micopt_lut *frame_lut,const uint16_t *touch_edges){
 if(gamma_descriptor)*gamma_descriptor=0;
 const unsigned face_active=q->version==TALKMAN_AEC_FACE_VERSION;
 const uint32_t still_limit=q->tail_reserved;
 char still_property[PROP_VALUE_MAX]={0};
 if(still_limit)
  __system_property_get(front_mode?TALKMAN_FRONT_STILL_PROPERTY:TALKMAN_REAR_STILL_PROPERTY,still_property);
 struct talkman_windows_face_roi face={0};
 if(q->magic!=TALKMAN_AEC_MAGIC||(!face_active&&q->version!=TALKMAN_AEC_VERSION)||q->profile>1||
    q->profile!=(unsigned)front_mode||q->limits.profile!=q->profile||q->statistics.sequence!=q->sequence||!q->epoch||
    !q->start_us||q->queued_us<q->start_us||q->locked>1||q->video>1||(q->video&&still_limit)||
    q->winlock>1||q->awb_locked>q->winlock||
    (face_active?(!talkman_windows_face_input(q,&face)||q->locked):(q->reserved[0]||q->reserved[1]))||
    (still_limit&&(q->locked||still_limit!=q->limits.max_exposure_us||
                   still_limit!=(front_mode?talkman_front_still_limit(still_property):
                                            talkman_rear_still_limit(still_property))))||
    q->ev_sixths< -18||q->ev_sixths>18)return 1;
 struct talkman_windows_face_roi touch={0};
 /* The extension is never emitted for locked/zero/invalid touch. Reject
  * malformed v6 before constructing or calling any original frame math. */
 if(touch_edges&&(q->locked||!talkman_touch_present(touch_edges)||
    !talkman_touch_troi(&q->statistics.grid,touch_edges,&touch)))return 1;
 const int use_touch=touch_edges&&original_touch_enabled();
 /* configured marks the settings bind for release, not complete construction. */
 if(e->construct_error)return 10+e->construct_error;
 if(!e->configured){
  if(!original_aec_limits_valid(&q->limits)||q->limits.profile!=(unsigned)front_mode)return 11;
  int status=original_aec_construct(e,&q->limits);
  if(status){e->construct_error=status;return 10+status;}
 }
 if(memcmp(&e->limits,&q->limits,sizeof(e->limits)))return 2;
 /* Never clear an unowned latch. On the first valid no-touch frame after
  * our touch, release its AE list before reapplying a current face. */
 if(!use_touch&&e->touch_owned){
  if(*(uint8_t *)(e->wb.settings+0x1e0))
   FN(f1,0x48db90)(e->wb.settings);
  e->touch_owned=0;
 }
 if(use_touch&&e->touch_owned&&!*(uint8_t *)(e->wb.settings+0x1e0))e->touch_owned=0;
 if(face_active||e->face_active){
  uintptr_t s=e->wb.settings;
  /* The face selector flag (r3=1) yields to the original touch-ROI lock.
   * cnips3a_apply_face_roi 0x452fcc sets the AE and AWB lists for both
   * cameras. With re16.facemap=0 the rear stays AE only, as before. */
  const int awb_face=q->profile==1||e->wb.facemap;
  if(awb_face)
   FN(f4,0x48d970)(s,face_active,(uintptr_t)&face,1);
  FN(f4,0x48deb4)(s,face_active,(uintptr_t)&face,1);
  /* The AWB adapter treats count zero as no update. Use its explicit
   * signed-negative path to clear the persistent packed ROI count. */
  if(awb_face&&!face_active)
   FN(f3,0x499478)(e->wb.adapter,UINT32_MAX,0);
  e->face_active=face_active;
 }
 /* Type 0 is an AE-only region; the existing face/AWB selector above stays
  * unchanged. Do not seize a preexisting latch we do not own. */
 if(use_touch&&(e->touch_owned||!*(uint8_t *)(e->wb.settings+0x1e0))){
  FN(f4,0x48deb4)(e->wb.settings,1,(uintptr_t)&touch,0);
  e->touch_owned=*(uint8_t *)(e->wb.settings+0x1e0)!=0;
 }
 struct talkman_awb_reply wb={0};int status=original_awb_statistics(&e->wb,&q->statistics);if(status)return 100+status;
 uintptr_t d=e->config,r=e->results,s=e->wb.settings,st=e->wb.statistics;
 /* MFT 10019a74, Icaros 1004025c. NOT 1:1 with Windows. The mapped
  * setter updates scheduler state too. Keep all three physical caps bound
  * to the live limits and leave the separate still solver untouched. */
 if(q->video!=e->video){
  if(q->video)e->saved_still_us=ae_u32(s,0x2b8);
  else ae_w32(s,0x2b8,e->saved_still_us);
  FN(ae_f2,0x495f8c)(d,q->video?5:0);
  e->video=q->video;
 }
 if(q->video&&ae_u32(s,0x2b8)>q->limits.max_exposure_us)
  ae_w32(s,0x2b8,q->limits.max_exposure_us);
 if(still_limit){
  /* 48cc5c stage 5 takes the still capability slot (+0x228) and
   * auto-still duration (+0x2b8). Clamp to the selected DCC limit. */
  ae_w32(d,0x3c,5);
  ae_w32(s,0x2b8,still_limit);
 }
 /* Original ConfigExposureCompensation443894 stores this float at the three
  * settings offsets4438dc/e0/e4; native input is the measured n/6 control. */
 float ev=(float)q->ev_sixths/6.f;memcpy((void *)(s+0x10),&ev,4);memcpy((void *)(s+0x1a0),&ev,4);memcpy((void *)(s+0x150),&ev,4);
 ae_w8(d,0xaa,1);ae_w8(d,0xab,1);ae_w8(d,0xac,0);
 /* CNips3A::Run3A 452100:50-84: d+0x54/58/88/8c/90/94/98/9c advance once per frame; d+0xb2/0xb6 take
  * aStatistics+0x145 (LastExposurePending) and +0x146 (flash). Pending frames never reach this engine
  * (gain_stats skips them) and flash uses the native route, so both are 0. */
 const unsigned counters[]={0x54,0x58,0x90,0x94,0x88,0x8c,0x98,0x9c};
 for(unsigned i=0;i<(e->run3a?8u:4u);++i)ae_w32(d,counters[i],ae_u32(d,counters[i])+1);
 if(e->run3a){ae_w8(d,0xb2,0);ae_w8(d,0xb6,0);}
 /* NOT 1:1 with Windows. Mirror Icaros 10040514/10040648 in mapped
  * scheduler inputs. AE receives d+8, so control+0xe is d+0x16. */
 if(q->winlock){ae_w8(d,0x16,q->locked);ae_w8(d,0x36,q->awb_locked);}
 FN(f3,0x4960f0)(d,r+8,0);
 if(q->awb_locked){
  wb=e->held_wb;
 }else{
  /* Run3A 0x452100: arg5 is config+0x18, not a preview boolean.
   * The scheduler writes the byte, Run3A supplies the current stage. */
  if(e->run_awb_controls){
   ae_w32(d,0x1c,ae_u32(d,0x3c));
   if(!e->logged_awb_controls){
    e->logged_awb_controls=1;
    __android_log_print(ANDROID_LOG_INFO,"TalkmanWindowsAEC",
     "RE16_AEC_AWB_CONTROLS profile=%d source=Run3A control0=%u control1=%u",
     front_mode,(unsigned)*(uint8_t *)(d+0x18),ae_u32(d,0x1c));
   }
  }
  original_awb_solve(&e->wb,&q->statistics,&wb,e->run_awb_controls?d+0x18:0);
  if(q->winlock)e->held_wb=wb;
  FN(f3,0x48efa4)(r,e->wb.adapter+8,0);
  uint8_t skip=*(uint8_t *)(e->wb.adapter+0x78);ae_w8(d,0xb7,skip);
  /* Run3A never clears d+0xb4 here: it is the previous AE pass's aec+0x16c, written after AE below. */
  if(!skip){ae_w32(d,0x74,ae_u32(d,0x74)+1);ae_w32(d,0x90,0);if(!e->run3a)ae_w8(d,0xb4,0);}
  FN(f3,0x4960f0)(d,r+8,0);
 }
 e->fnf_ok=0;
 if(original_re16_la40_enabled())original_micopt_frame(e,q,frame_lut);
 if(*(uint8_t *)(d+0xa4)&&ae_u32(d,0x4c)!=5&&(!q->locked||q->winlock)){
  FN(f3,0x48cc5c)(s,ae_u32(d,0x3c),0);
  original_antiband_frame(e);
  ae_w8(st,0x163,0);ae_w8(st,0x164,0);ae_w8(st,0x2e6,1);ae_w8(st,0x2e5,1);
  FN(f3,0x4953ec)(st,r,ae_u32(d,0x3c));uintptr_t input=FN(f1,0x494104)(st),previous=FN(f1,0x48eca8)(r);
  ae_w32(d,0xc,ae_u32(d,0x3c));uint32_t stage=ae_u32(d,0x4c);ae_w8(d,0x15,stage==3||stage==4||stage==5);
  if(*(uint8_t *)(d+0xb5))ae_w8(d,0x14,1);
  FN(f6,0x4891b0)(e->aec,input,s+4,previous,d+8,e->commands+0xa4);
  /* B03: read-only copy of this step's metrics for the FnF query (fnf_stats.h). */
  e->fnf_frame=q->statistics.frame;
  e->fnf_ok=talkman_fnf_collect((const uint8_t *)e->aec,(const uint8_t *)(uintptr_t)ae_u32(e->aec,8),
                                ae_u32(r,0x18bc),e->fnf_values);
  /* Run3A 452100:222-241: ISP DG cap by 3A stage d+0x3c (viewfinder 0/1/3 uses s+0x3a0). */
  uint32_t cap=ae_u32(s,*(uint8_t *)(s+0x328)?0x394:0x38c);
  if(e->run3a){
   uint32_t mode=ae_u32(d,0x3c);
   if(mode==0||mode==1||mode==3)cap=ae_u32(s,0x3a0);
   else if(mode!=2&&mode!=4&&mode!=6&&mode!=7)cap=ae_u32(s,0x39c);
  }
  FN(f3,0x48ee84)(r,e->aec+0x120,cap);
  if(gamma_descriptor)*gamma_descriptor=*(const uint8_t *)(r+0x1950);
  ae_w32(d,0x5c,ae_u32(d,0x5c)+1);ae_w8(d,0xae,0);
  /* Run3A 452100:236-258 post-AE bookkeeping (0x4929b4 zone feedback and the 0x9c9 flag have no consumer here). */
  if(e->run3a){
   if(*(uint8_t *)(d+0x35))ae_w8(d,0x13,0);
   ae_w8(d,0xaf,0);ae_w32(d,0x88,0);ae_w32(d,0x6c,ae_u32(d,0x6c)+1);
   if(*(uint8_t *)(d+0xb4))ae_w32(d,0x84,ae_u32(d,0x84)+1);
   ae_w8(d,0xb4,*(uint8_t *)(e->aec+0x16c));
   FN(f3,0x4960f0)(d,r+8,0);
  }
 }
 if(ae_u32(ae_u32(e->aec,8),4))return 3;
 if(!still_limit&&ae_u32(e->commands,0x6c)){
  uint32_t want=original_bracketing_requested();
  if(want!=e->bracket_mode){int st=original_bracketing_set_mode(e,want);fprintf(stderr,"ORIGINAL_BRACKETING_MODE %u status=%d\n",want,st);}
  original_bracketing_frame(e);
  if(++e->bracket_frames%2==0||ae_u32(e->commands,0x88)==0||ae_u32(e->commands,0x88)==10)original_bracketing_publish(e,q->statistics.frame);
 }
 memcpy(reply->original_AE,(void *)(e->aec+0x120),sizeof(reply->original_AE));
 memcpy(reply->original_WB,wb.original_output,sizeof(reply->original_WB));reply->grid_fnv=wb.grid_fnv;reply->factory_base_iso=e->factory_iso;
 reply->split_gain_q8[0]=ae_u16(r,0x20);reply->split_gain_q8[1]=ae_u16(r,0x24);return 0;
}
#endif
