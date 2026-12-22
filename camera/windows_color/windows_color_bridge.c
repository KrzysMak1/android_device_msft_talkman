/* System-wide stock Windows base color only: no claim of complete IQ/3A.
 * The lossless table stores original pre-WB CCM results for Q8 responses.
 * Native WB, manual transform, flash, effects, tone, NR and AEC remain native.
 */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <time.h>
#include <sys/stat.h>
#include "../preview_diagnostics.h"
#include <pthread.h>
#include <dlfcn.h>
#include <android/log.h>
#include "front_colour_diag.h"
#include "lsc_client.h"
#include "color_table_identity.h"
#include "../windows_lsc/talkman_nvm_check.h"
#include "windows_saturation.h"
#include "windows_vibrance_snapshot.h"
#include "windows_srgb_pack.h"
#include "winsrgb_diag.h"
#include "../windows_awb/applied_wb.h"
#include "color_calibration_file.h"
#define LOG(...) __android_log_print(4,"TalkmanWindowsColor",__VA_ARGS__)
struct run {uint16_t end,reserved;int32_t matrix[9];};
_Static_assert(sizeof(struct run)==40,"RLE format ABI");
struct table {const uint32_t *rows;const struct run *runs;};
static struct table tables[4];
static pthread_once_t once[4]={PTHREAD_ONCE_INIT,PTHREAD_ONCE_INIT,PTHREAD_ONCE_INIT,PTHREAD_ONCE_INIT};
static unsigned reported[2];
static unsigned front_colour_reports;
static pthread_mutex_t vibrance_lock = PTHREAD_MUTEX_INITIALIZER;
static struct talkman_re16_vibrance_snapshot vibrance_latest;
static unsigned vibrance_reports;
static pthread_mutex_t srgb_lock = PTHREAD_MUTEX_INITIALIZER;
static struct talkman_re16_srgb_snapshot srgb_latest;
static unsigned srgb_reports;

static int yboost_enabled(void) {
 char v[PROP_VALUE_MAX]={0};
 return __system_property_get("persist.vendor.camera.talkman.re16.yboost",v)==1 && v[0]=='1';
}
static int re16_vibrance_enabled(void) {
 char v[PROP_VALUE_MAX]={0};
 return __system_property_get(TALKMAN_RE16_VIBRANCE_PROP,v)==1 && v[0]=='1';
}

static int re16_srgb_enabled(void) {
 char v[PROP_VALUE_MAX]={0};
 return __system_property_get(TALKMAN_RE16_SRGB_PROP,v)==1 && v[0]=='1';
}

__attribute__((visibility("default")))
int talkman_re16_vibrance_snapshot_v1(struct talkman_re16_vibrance_snapshot *out) {
 if(!out||yboost_enabled())return 1;
 pthread_mutex_lock(&vibrance_lock);
 *out=vibrance_latest;
 pthread_mutex_unlock(&vibrance_lock);
 return out->version==TALKMAN_RE16_VIBRANCE_VERSION?0:1;
}

__attribute__((visibility("default")))
int talkman_re16_srgb_snapshot_v1(struct talkman_re16_srgb_snapshot *out) {
 if(!out)return 1;
 pthread_mutex_lock(&srgb_lock);
 *out=srgb_latest;
 pthread_mutex_unlock(&srgb_lock);
 return out->version==TALKMAN_RE16_SRGB_VERSION?0:1;
}
static uint64_t sensor_components(unsigned sensor){
 void *handle=dlopen(sensor?"/vendor/lib/libmmcamera_ducati.so":"/vendor/lib/libmmcamera_mot_imx230_longexp.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);if(!handle)return 0;
 uint64_t (*get)(void)=dlsym(handle,sensor?"talkman_ducati_components_q8":"talkman_sensor_components_q8");uint64_t pair=get?get():0;dlclose(handle);return pair;
}
static int count_stream_type(void *data,void *counts){
 if(data){uint32_t type=((const uint32_t *)data)[1];if(type==1||type==3||type==4)*(uint32_t *)counts|=1u<<type;
  if(type==5||type==6){uint32_t streaming=*(const uint32_t *)((const uint8_t *)data+0x13c);if(streaming==1)*(uint32_t *)counts|=1u<<3;else if(streaming==0||streaming==2)*(uint32_t *)counts|=1u<<type;}}
 return 1;
}
static int stream_mode(void *context,const void *event,int trace){
 /* This exact vendor util takes isp_sub_module_t, identity, out-info.
  * Actual mct_stream_info_t starts with identity and stream_type; the
  * native update_streaming_mode reads this same type at+4.
  * Never infer STILL merely from a snapshot chromatix being loaded.
  */
 void *lib=dlopen("libmmcamera_isp_sub_module.so",RTLD_NOW|RTLD_LOCAL|RTLD_NOLOAD);if(!lib)return -1;
 int (*get)(void *,uint32_t,void **)=dlsym(lib,"isp_sub_module_util_get_stream_info");
 uint32_t id;memcpy(&id,(const uint8_t *)event+4,4);void *info=NULL;
 int type=get&&get(context,id,&info)&&info&&*(const uint32_t *)info==id?(int)*((const uint32_t *)info+1):-1;
 int streaming=(type==5||type==6)?(int)*(const uint32_t *)((const uint8_t *)info+0x13c):-1;
 uint32_t types=0;
 if(type==10){
  /* Real 3A updates use the session PARM identity. The original MCT
   * traversal reads its own list ABI while the owner mutex protects the
   * stream-info lifetime. A shared realtime ISP path uses VIEWFINDER;
   * a snapshot-only path uses STILL. An unclassified path keeps base CCM.
   * This does not claim a separate still-processing pass for ZSL frames.
   */
  int (*traverse)(void *,int (*)(void *,void *),void *)=dlsym(lib,"mct_list_traverse");
  if(traverse){pthread_mutex_lock((pthread_mutex_t *)((uint8_t *)context+0x10));traverse(*(void **)((uint8_t *)context+0x18),count_stream_type,&types);pthread_mutex_unlock((pthread_mutex_t *)((uint8_t *)context+0x10));}
 }
 dlclose(lib);
 if(trace)LOG("CCM stream identity=%08x type=%d streaming=%d configuredTypes=%x",id,type,streaming,types);
 if(type==3)return 1; /* CAM_STREAM_TYPE_SNAPSHOT */
 if(type==1||type==4)return 0; /* PREVIEW or VIDEO */
 if(type==5||type==6){if(streaming==1)return 1;if(streaming==0||streaming==2)return 0;}
 if(type==10){if(types&((1u<<1)|(1u<<4)|(1u<<5)|(1u<<6)))return 0;if(types==(1u<<3))return 1;}
 return -1; /* Session parameters, callback and RAW are not capture intent. */
}
static uint32_t fnv(const uint8_t *b,size_t n) {
 uint32_t h=2166136261u;for(size_t i=0;i<n;++i)h=(h^b[i])*16777619u;return h;
}
static void load_table(unsigned sensor) {
 const struct expected_color_table *e=expected_tables+sensor;
 uint32_t nvm_fnv=e->nvm_fnv;
 if(e->per_unit){
  /* Per-phone table: bound to THIS phone's NVM (structurally validated),
   * not to one unit's exact bytes. */
  const int front=e->sensor==1;
  const char *dcc=front?"/vendor/etc/camera/windows-front.dcc":"/vendor/etc/camera/windows-rear.dcc";
  const char *nvm=front?"/data/vendor/camera/windows-owner-front-parsed-nvm.bin":
      "/data/vendor/camera/windows-owner-parsed-nvm.bin";
  const int valid_dcc=color_calibration_matches(dcc,front?1388471u:1721992u,e->dcc_fnv);
  struct talkman_nvm_info info;int why=0;void *image=talkman_nvm_load(nvm,front,NULL,&info,&why);
  const int valid_nvm=image!=NULL;free(image);
  LOG("WIN_OWNER_CCM sensor=%u dcc=%d nvm=%d reason=%d fnv=%08x",e->sensor,valid_dcc,valid_nvm,why,valid_nvm?info.fnv:0);
  if(!valid_dcc||!valid_nvm)return;
  nvm_fnv=info.fnv;
 }
 int fd=open(e->path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
 if(fd<0){LOG("Stock base-color table absent sensor=%u; retaining native CCM",sensor);return;}
 struct stat st;
 if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_size<0||!color_table_size_ok(e,(uint64_t)st.st_size)){
  close(fd);LOG("Invalid color-table size sensor=%u",sensor);return;}
 const uint32_t *p=mmap(NULL,st.st_size,PROT_READ,MAP_PRIVATE,fd,0);close(fd);if(p==MAP_FAILED)return;
 /* Common structure (header, row offsets, runs); stock slots also pin their
  * shipped hashes, per-phone slots are bound to this phone's NVM hash. */
 if(!color_table_valid(p,(size_t)st.st_size,e,nvm_fnv))goto invalid;
 const uint32_t *rows=p+16;const struct run *runs=(const struct run *)(rows+482);
 tables[sensor].rows=rows;tables[sensor].runs=runs;
 LOG("Original Windows base-color table verified slot=%u points=231361 Q14 losslessRLE nvm=%08x defaultAEC",sensor,nvm_fnv);return;
invalid:
 munmap((void *)p,st.st_size);LOG("Color-table identity/checksum failed sensor=%u; retaining native CCM",sensor);
}
static void load_rear(void){load_table(0);}static void load_front(void){load_table(1);}static void load_owner(void){load_table(2);}
static void load_owner_front(void){load_table(3);}
static void winsrgb_report_candidate(unsigned sensor, uint32_t identity, unsigned profile,
                                   uint32_t session, const struct talkman_applied_wb *awb,
                                   const struct color_original_request *request,
                                   const struct color_srgb_reply *reply, int status)
{
 static unsigned reports;
 if(talkman_preview_quiet()||__atomic_fetch_add(&reports,1,__ATOMIC_RELAXED)>=240)return;
 struct timespec now;
 if(clock_gettime(CLOCK_MONOTONIC,&now))return;
 uint64_t us=(uint64_t)now.tv_sec*1000000u+now.tv_nsec/1000u;
 LOG("WIN_SRGB_SOURCE sensor=%u fingerprint=%08x profile=%u id=%08x srcFrame=%u "
     "monoUs=%llu seq=%u awbHash=%08x mode=%u still=%u AG=%u DG=%u status=%d workerStatus=%u "
     "plain=%d/%d/%d/%d/%d/%d/%d/%d/%d full=%d/%d/%d/%d/%d/%d/%d/%d/%d",
     sensor,identity,profile,session,awb->frame,(unsigned long long)us,reply->plain.sequence,
     fnv(request->original_awb,sizeof(request->original_awb)),awb->windows_mode,
     request->magic==COLOR_ORIGINAL_STILL_MAGIC,request->analog_q8,request->digital_q8,
     status,reply->plain.status,reply->plain.matrix[0],reply->plain.matrix[1],
     reply->plain.matrix[2],reply->plain.matrix[3],reply->plain.matrix[4],
     reply->plain.matrix[5],reply->plain.matrix[6],reply->plain.matrix[7],
     reply->plain.matrix[8],reply->full[0],reply->full[1],reply->full[2],
     reply->full[3],reply->full[4],reply->full[5],reply->full[6],reply->full[7],reply->full[8]);
}

typedef int (*original_fn)(void *,void *,void *);
__attribute__((visibility("default")))
int talkman_windows_color_awb(void *module,void *context,void *event,original_fn original) {
 char enabled[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.wincolor",enabled);
 if(!module||!context||!event||enabled[0]!='1'||enabled[1])return original(module,context,event);
 const uint8_t *ctx=context,*chromatix=*(const uint8_t *const *)(ctx+0x1c);
 if(!chromatix)return original(module,context,event);
 uint32_t identity=fnv(chromatix+0x4080,0x104);unsigned sensor;
 if(identity==0x352a339e||identity==0x519d04c0)sensor=0;
 else if(identity==0xcb872a85||identity==0xa0973fbe)sensor=1;
 else return original(module,context,event);
 const uint8_t *awb=*(const uint8_t *const *)((const uint8_t *)event+0x14);
 const uint8_t *state=*(const uint8_t *const *)(ctx+0x312c);
 if(!awb||!state)return original(module,context,event);
 /* AWB+0x150 is the donor automatic CCM enable flag, NOT manual override.
  * These exact context fields are read by the stock manual_update/flash path.
  * Explicit transform (mode0) and non-OFF flash keep the unmodified consumer. */
 uint32_t correction,flash;memcpy(&correction,ctx+0x88,4);memcpy(&flash,state+0xcbc,4);
 char diagnostic[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.windiag",diagnostic);
 int trace=diagnostic[0]=='1';
 if(trace)
  LOG("CCM gates sensor=%u fingerprint=%08x correction=%u flash=%u",sensor,identity,correction,flash);
 const int front_diag=sensor==1&&front_colour_diag_enabled()&&
     __atomic_fetch_add(&front_colour_reports,1,__ATOMIC_RELAXED)<400;
 if(front_diag&&(!correction||flash))
  LOG("WIN_FRONT_COLOUR_CCM route=native fingerprint=%08x correction=%u flash=%u",
      identity,correction,flash);
 if(!correction||flash)return original(module,context,event);
 float gains[3];memcpy(gains,awb+8,sizeof(gains));
 for(unsigned i=0;i<3;++i)if(!isfinite(gains[i])||gains[i]<0.0625f||gains[i]>32.0f)return original(module,context,event);
 float rr=256.0f*gains[1]/gains[0],bb=256.0f*gains[1]/gains[2];
 if(rr<31.5f||rr>=512.5f||bb<31.5f||bb>=512.5f)return original(module,context,event);
 unsigned red=(unsigned)(rr+0.5f),blue=(unsigned)(bb+0.5f);
 unsigned profile=sensor;
 {char owner[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.ownercolor",owner);
  if(owner[0]=='1'&&!owner[1]){unsigned slot=sensor?3:2;pthread_once(&once[slot],sensor?load_owner_front:load_owner);if(tables[slot].rows)profile=slot;}}
 pthread_once(&once[profile],profile==3?load_owner_front:profile==2?load_owner:profile==1?load_front:load_rear);const struct table *t=tables+profile;
 if(front_diag&&!t->rows)
  LOG("WIN_FRONT_COLOUR_CCM route=native reason=missing-table slot=%u fingerprint=%08x",profile,identity);
 if(!t->rows)return original(module,context,event);
 unsigned lo=t->rows[red-32],hi=t->rows[red-31];
 while(lo<hi){unsigned mid=lo+(hi-lo)/2;if(t->runs[mid].end<blue-32)lo=mid+1;else hi=mid;}
 const int32_t *matrix=t->runs[lo].matrix;
 struct color_reply dynamic={0};uint64_t components=0;int still=-1,original_gain=0,original_wb=0;
 struct color_srgb_reply srgb_ext={0};int srgb_ext_ok=0;
 int re16_srgb=re16_srgb_enabled();
 struct talkman_applied_wb applied={0};uint32_t native_cct;memcpy(&native_cct,awb+20,4);
 uint32_t session;memcpy(&session,(const uint8_t *)event+4,4);
 int full_wb=!talkman_awb_applied_lookup(sensor,session,gains,native_cct,&applied)&&applied.version==1;
 if(full_wb){const uint8_t *indices=applied.original_output+92;float weights[4];memcpy(weights,indices+4,sizeof(weights));float sum=0;
  int kelvin_sentinel=applied.windows_mode==6&&indices[0]==255&&indices[1]==255;
  if(!kelvin_sentinel&&(indices[0]>=28||indices[1]>=28))full_wb=0;
  for(unsigned i=0;i<4;++i){if(!isfinite(weights[i])||weights[i]<0||weights[i]>1)full_wb=0;sum+=weights[i];}
  if(kelvin_sentinel?sum!=0:(sum<.999f||sum>1.001f))full_wb=0;
 }
 if(profile>=2){
  components=sensor_components(sensor);still=stream_mode(context,event,trace);
  if(components&&still>=0){
   struct color_request q={still?COLOR_STILL_MAGIC:COLOR_VIEW_MAGIC,0,red|(blue<<16),(uint32_t)(components>>32),(uint32_t)components};
   if(full_wb){
    struct color_original_request original_request={.magic=still?COLOR_ORIGINAL_STILL_MAGIC:COLOR_ORIGINAL_VIEW_MAGIC,.analog_q8=q.analog_q8,.digital_q8=q.digital_q8};
    memcpy(original_request.original_awb,applied.original_output,sizeof(original_request.original_awb));
    int original_status=-1;
    if(winsrgb_enabled()||re16_srgb){
     original_status=talkman_srgb_query(sensor,&original_request,&srgb_ext);
     if(winsrgb_enabled())
      winsrgb_report_candidate(sensor,identity,profile,session,&applied,&original_request,
                               &srgb_ext,original_status);
     if(!original_status){dynamic=srgb_ext.plain;srgb_ext_ok=1;}
    }
    if(original_status)original_status=talkman_original_color_query(sensor,&original_request,&dynamic);
    if(!original_status){matrix=dynamic.matrix;original_gain=1;original_wb=1;}
    else if(trace)LOG("CCM original transport sensor=%u status=%d workerStatus=%u mode=%u CCT=%u gains=%u/%u/%u limited=%u/%u/%u indices=%u/%u",sensor,original_status,dynamic.status,applied.windows_mode,*(uint32_t *)(applied.original_output+24),*(uint32_t *)(applied.original_output+44),*(uint32_t *)(applied.original_output+48),*(uint32_t *)(applied.original_output+52),*(uint32_t *)(applied.original_output+56),*(uint32_t *)(applied.original_output+60),*(uint32_t *)(applied.original_output+64),applied.original_output[92],applied.original_output[93]);
   }
   if(!original_gain&&!talkman_color_query(sensor,&q,&dynamic)){matrix=dynamic.matrix;original_gain=1;}
  }
 }
 if(re16_srgb){
  int use_full=srgb_ext_ok&&full_wb&&
      windows_srgb_full_is_coherent(applied.original_output,srgb_ext.full);
  const int32_t *pack_q14=use_full?srgb_ext.full:matrix;
  float wb_in[3]={gains[0],gains[1],gains[2]};
  if(use_full){
   uint32_t wb_raw[3];
   memcpy(wb_raw,applied.original_output,sizeof(wb_raw));
   for(unsigned c=0;c<3;++c)wb_in[c]=(float)wb_raw[c]/256.0f;
  }
  uint32_t wb40_w[2]={0},cc40_w[13]={0},q_code=2u;
  float wb_ovf=1.0f,extra_app=1.0f,wb_cap[3]={1.0f,1.0f,1.0f};
  int16_t zero_off[3]={0,0,0};
  windows_wb40_pack_v1(wb_in,wb40_w,&wb_ovf,wb_cap);
  windows_cc40_gen_scale_pack_v1(pack_q14,zero_off,1.0f,wb_ovf,cc40_w,&q_code,&extra_app);
  struct timespec ts;uint64_t now_us=0;
  if(!clock_gettime(CLOCK_MONOTONIC,&ts))
   now_us=(uint64_t)ts.tv_sec*1000000u+(uint64_t)ts.tv_nsec/1000u;
  pthread_mutex_lock(&srgb_lock);
  srgb_latest=(struct talkman_re16_srgb_snapshot){
   .version=TALKMAN_RE16_SRGB_VERSION,.sensor=sensor,
   .session=session&0xffff0000u,.sequence=srgb_latest.sequence+1u,
   .mono_us=now_us,.q_code=q_code,.used_full=(uint32_t)use_full,
   .wb_overflow=wb_ovf,.extra_applied=extra_app,
  };
  memcpy(srgb_latest.wb40_words,wb40_w,sizeof(wb40_w));
  memcpy(srgb_latest.cc40_words,cc40_w,sizeof(cc40_w));
  memcpy(srgb_latest.wb_rgb,wb_cap,sizeof(wb_cap));
  pthread_mutex_unlock(&srgb_lock);
  unsigned rep=__atomic_fetch_add(&srgb_reports,1,__ATOMIC_RELAXED);
  if(rep<24||rep%120==0)
   LOG("RE16_SRGB_STATE sensor=%u session=%08x mode=%s q=%u ovf=%.4f extra=%.4f "
       "wb=%.4f/%.4f/%.4f wb40=%08x/%08x cc0=%03x/%03x/%03x",
       sensor,session&0xffff0000u,use_full?"full":"plain-safe",q_code,wb_ovf,extra_app,
       wb_cap[0],wb_cap[1],wb_cap[2],wb40_w[0],wb40_w[1],cc40_w[0],cc40_w[1],cc40_w[2]);
 }
 /* The original consumer reads only event+0x14 and AWB through0x177.
  * Make private copies: other stats consumers must see their original data. */
 uint32_t copied_event[6],copied_awb[0x178/4];memcpy(copied_event,event,sizeof(copied_event));memcpy(copied_awb,awb,sizeof(copied_awb));
 copied_event[5]=(uintptr_t)copied_awb;copied_awb[0x150/4]=1;
 float native_matrix[9];for(unsigned i=0;i<9;++i)native_matrix[i]=(float)matrix[i]/16384.0f;
 float base_matrix[9];memcpy(base_matrix,native_matrix,sizeof(base_matrix));
 float saturation=1;
 int sat_q8=0;
 int yboost=yboost_enabled();
 int re16_vib=!yboost&&re16_vibrance_enabled();
 if(re16_vib){
  unsigned ag=(uint32_t)(components>>32),dg=(uint32_t)components;
  if(!ag||!dg){uint64_t c=sensor_components(sensor);ag=(uint32_t)(c>>32);dg=(uint32_t)c;}
  if(ag>=256&&ag<=4096&&dg>=256&&dg<=65535){
   uint32_t total_q8=0;float vib_str=0,skin_str=0,yb_sat=1.0f;
   char knee[PROP_VALUE_MAX]={0};
   int win_step=__system_property_get("persist.vendor.camera.talkman.re16.vibstep",knee)==1 && knee[0]=='1';
   windows_vibrance_dcc_select(win_step,sensor,ag,dg,&total_q8,&vib_str,&skin_str,&yb_sat);
   struct timespec ts;uint64_t now_us=0;
   if(!clock_gettime(CLOCK_MONOTONIC,&ts))
    now_us=(uint64_t)ts.tv_sec*1000000u+(uint64_t)ts.tv_nsec/1000u;
   pthread_mutex_lock(&vibrance_lock);
   vibrance_latest=(struct talkman_re16_vibrance_snapshot){
    .version=TALKMAN_RE16_VIBRANCE_VERSION,.sensor=sensor,
    .session=session&0xffff0000u,.total_q8=total_q8,
    .sequence=vibrance_latest.sequence+1u,.mono_us=now_us,
    .vib_strength=vib_str,.skin_strength=skin_str,.yboost_sat=yb_sat,
   };
   pthread_mutex_unlock(&vibrance_lock);
   unsigned rep=__atomic_fetch_add(&vibrance_reports,1,__ATOMIC_RELAXED);
   if(rep<24||rep%120==0)
    LOG("RE16_VIBRANCE_STATE sensor=%u session=%08x totalQ8=%u AG=%u DG=%u vib=%.3f skin=%.3f yboost=%.4f ccmClean=1 winStep=%d",
        sensor,session&0xffff0000u,total_q8,ag,dg,vib_str,skin_str,yb_sat,win_step);
  }
 }else if(!yboost){
  char sat[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.winsat",sat);
  if(sat[0]=='1'&&!sat[1]&&original_gain){
   unsigned ag=(uint32_t)(components>>32),dg=(uint32_t)components;
   if(ag>=256&&ag<=4096&&dg>=256&&dg<=65535){
    /* Icaros 0x100cf2c4..2d6. Keep the effect out of Camera2's CCM.
     * NIE 1:1 z Windows: legacy winsat still works before gamma. */
    char exact[PROP_VALUE_MAX]={0};
    sat_q8=__system_property_get("persist.vendor.camera.talkman.re16.satq8",exact)==1 && exact[0]=='1';
    unsigned total=sat_q8?windows_vibrance_total_gain_q8(ag,dg):(ag*dg+128)/256;
    saturation=windows_sat_gain(sensor,total);
    if(saturation!=1)windows_sat_matrix(native_matrix,saturation);
   }
  }
 }
 memcpy((uint8_t *)copied_awb+0x154,native_matrix,sizeof(native_matrix));
 uint32_t applied_bits[9];
 if(front_diag)memcpy(applied_bits,native_matrix,sizeof(applied_bits));
 int status=original(module,context,copied_event);
 if(front_diag){
  const uint32_t awb_hash=full_wb?fnv(applied.original_output,sizeof(applied.original_output)):0;
  LOG("WIN_FRONT_COLOUR_CCM id=%08x srcFrame=%u awbHash=%08x fingerprint=%08x "
      "slot=%u still=%d route=%s status=%d CCT=%u response=%u/%u AWB=%.6f/%.6f/%.6f "
      "AG=%u DG=%u desaturation=%u saturation=%.6f q14=" FRONT_COLOUR_MATRIX_FMT
      " appliedFloat=%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x/%08x",
      session,original_wb?applied.frame:0,awb_hash,identity,profile,still,
      original_wb?"full-awb":original_gain?"response":"table",status,native_cct,red,blue,
      gains[0],gains[1],gains[2],(uint32_t)(components>>32),(uint32_t)components,
      dynamic.desaturation,saturation,FRONT_COLOUR_MATRIX_ARGS(matrix),
      applied_bits[0],applied_bits[1],applied_bits[2],applied_bits[3],applied_bits[4],
      applied_bits[5],applied_bits[6],applied_bits[7],applied_bits[8]);
 }
 if(status){
  pthread_mutex_t *lock=(pthread_mutex_t *)((uint8_t *)context+0x10);
  pthread_mutex_lock(lock);
  /* This exact ISP40 ELF packs an AWB-supplied CCM into d4c/db4 but
   * reports Camera2's transform from its separate float table at cec.
   * Keep that public table in RGB order, using the same original Windows
   * coefficients as the hardware path. Its native trigger performs the
   * usual Q7 rational conversion. Never change the original AWB event.
   */
  memcpy((uint8_t *)state+0xcec,(re16_vib||re16_srgb||sat_q8)?base_matrix:native_matrix,sizeof(base_matrix));
  *(uint32_t *)((uint8_t *)context+0x48)=1;
  pthread_mutex_unlock(lock);
  if(saturation!=1&&trace)
   LOG("WINDOWS_YBOOST_SAT sensor=%u session=%08x sourceAWB=%u scale=%.5f AG=%u DG=%u",
       sensor,session&0xffff0000u,original_wb?applied.frame:0,saturation,
       (unsigned)(components>>32),(unsigned)components);
  if(trace||__atomic_fetch_add(&reported[sensor],1,__ATOMIC_RELAXED)<8)
   LOG("Windows base CCM consumed sensor=%u profile=%u response=%u/%u nativeCCT=%u row0=%.5f/%.5f/%.5f originalGain=%d AG=%u DG=%u still=%d desaturation=%u originalWB=%d AWBframe=%u",sensor,profile,red,blue,*(const uint32_t *)(awb+0x14),native_matrix[0],native_matrix[1],native_matrix[2],original_gain,(uint32_t)(components>>32),(uint32_t)components,still,dynamic.desaturation,original_wb,original_wb?applied.frame:0);
 }
 return status;
}
