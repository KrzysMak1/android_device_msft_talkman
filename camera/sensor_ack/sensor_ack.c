/* Observe completed calls from the pinned ARM32 sensor module. The optional
 * temperature path uses the paired tlit0/tlcl0 imports. Unknown requests/tables retain native behavior and
 * yield no confirmation. A kernel write result is not an applied-frame tag.
 */
#include "sensor_ack.h"
#include "dng_frame.h"
#include "../windows_arc/talkman_arc_win1to1.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <pthread.h>
#ifndef SENSOR_ACK_MODEL_TEST
#include <sys/system_properties.h>
#include <android/log.h>
#endif
#define ack_reg talkman_register_write
struct ack_setting {struct ack_reg *regs;uint16_t size,padding;uint32_t addr_type,data_type;uint16_t delay,padding2;};
struct ack_seq_reg {uint16_t address;uint8_t data[256];uint16_t size;};
struct ack_seq_setting {struct ack_seq_reg *regs;uint16_t size,padding;uint32_t addr_type;uint16_t delay,padding2;};
_Static_assert(sizeof(struct ack_seq_reg)==260,"native sequential entry");
struct ack_cfg {uint32_t type;union{char name[32];struct ack_setting *setting;}value;};
#define ACK_IOCTL_TEST 0xc09056c1u
#ifndef TALKMAN_TEMP_TEST
_Static_assert(sizeof(struct ack_seq_setting)==16,"native sequential setting");
_Static_assert(sizeof(void *)==4,"pinned ARM32 sensor module only");
_Static_assert(sizeof(struct ack_reg)==8,"actual register entry ABI");
_Static_assert(sizeof(struct ack_setting)==20,"actual table ABI");
_Static_assert(__builtin_offsetof(struct ack_cfg,value)==4,"sensor cfg pointer/name ABI");
#endif
struct ack_owner {int valid,fd,profile,active;dev_t dev;ino_t ino;uint32_t generation;};
struct ack_device {int valid;dev_t dev;ino_t ino;};
/* Native GET_SENSOR_INFO enumerates then closes the fd. Retain only the
 * verified character-device identity, so a later open needs no extra ioctl. */
static struct ack_device ack_devices[2];
static struct ack_owner ack_owners[16];
static struct talkman_sensor_ack ack_latest[2];
static uint64_t gain_since[2];
static struct talkman_register_write ack_tables[2][TALKMAN_REGISTER_COUNT_MAX];
static uint32_t ack_generation,ack_sequences[2];
static pthread_mutex_t ack_guard=PTHREAD_MUTEX_INITIALIZER;
/* Exact command recovered from pinned module: payload144bytes, cfg pointer+4. */
static int ack_sensor_request(unsigned long r){return r==ACK_IOCTL_TEST;}
static uint64_t ack_now_us(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;return(uint64_t)t.tv_sec*1000000+t.tv_nsec/1000;}
static uint32_t ack_next_generation(void){if(!++ack_generation)++ack_generation;return ack_generation;}
static struct ack_owner *ack_find(int fd){for(unsigned i=0;i<16;i++)if(ack_owners[i].valid&&ack_owners[i].fd==fd)return ack_owners+i;return NULL;}
__attribute__((unused)) static uint32_t ack_begin(int fd){
 pthread_mutex_lock(&ack_guard);struct ack_owner *o=ack_find(fd);uint32_t g=o?o->generation:0;pthread_mutex_unlock(&ack_guard);return g;
}
static uint32_t ack_prepare(int fd){
 struct stat st;if(fstat(fd,&st)||!S_ISCHR(st.st_mode))return 0;
 pthread_mutex_lock(&ack_guard);struct ack_owner *o=ack_find(fd);
 if(o&&o->dev==st.st_rdev&&o->ino==st.st_ino){uint32_t g=o->generation;pthread_mutex_unlock(&ack_guard);return g;}
 if(o){memset(ack_latest+o->profile,0,sizeof(ack_latest[0]));o->valid=0;}
 int profile=-1;unsigned matches=0;
 for(unsigned i=0;i<2;i++)if(ack_devices[i].valid&&ack_devices[i].dev==st.st_rdev&&ack_devices[i].ino==st.st_ino){profile=i;matches++;}
 if(matches!=1){pthread_mutex_unlock(&ack_guard);return 0;}
 if(!o)for(unsigned i=0;i<16;i++)if(!ack_owners[i].valid){o=ack_owners+i;break;}
 uint32_t g=0;if(o){g=ack_next_generation();*o=(struct ack_owner){1,fd,profile,1,st.st_rdev,st.st_ino,g};memset(ack_latest+profile,0,sizeof(ack_latest[0]));}
 pthread_mutex_unlock(&ack_guard);return g;
}
static void ack_invalidate(int fd,uint32_t generation,int revoke){
 pthread_mutex_lock(&ack_guard);struct ack_owner *o=ack_find(fd);
 if(o&&o->generation==generation){memset(ack_latest+o->profile,0,sizeof(ack_latest[0]));o->generation=ack_next_generation();if(revoke)o->valid=0;}
 pthread_mutex_unlock(&ack_guard);
}
static void ack_forget_device(dev_t dev,ino_t ino){
 pthread_mutex_lock(&ack_guard);
 for(unsigned i=0;i<2;i++)if(ack_devices[i].valid&&ack_devices[i].dev==dev&&ack_devices[i].ino==ino)ack_devices[i].valid=0;
 for(unsigned i=0;i<16;i++)if(ack_owners[i].valid&&ack_owners[i].dev==dev&&ack_owners[i].ino==ino){memset(ack_latest+ack_owners[i].profile,0,sizeof(ack_latest[0]));ack_owners[i].valid=0;}
 pthread_mutex_unlock(&ack_guard);
}
static int ack_decode(unsigned profile,const struct ack_setting *s,struct talkman_sensor_ack *out){
 static const uint16_t rear[]={0x0104,0x3028,0x0340,0x0341,0x0202,0x0203,0x0204,0x0205,0x020e,0x020f,0x0210,0x0211,0x0212,0x0213,0x0214,0x0215,0x0104};
 static const uint16_t front[]={0x0104,0x0340,0x0341,0x0202,0x0203,0x0204,0x0205,0x0104};
 /* Front with sensor digital gain (18Nov Windows SMIA++ split); legacy 8 still accepted. */
 static const uint16_t front_digital[]={0x0104,0x0340,0x0341,0x0202,0x0203,0x0204,0x0205,0x020e,0x020f,0x0210,0x0211,0x0212,0x0213,0x0214,0x0215,0x0104};
 if(!s||!s->regs||profile>1||(profile?(s->size!=8&&s->size!=16):s->size!=17)||s->addr_type!=2||s->data_type!=1||s->delay)return 0;
 const uint16_t *addresses=profile?(s->size==16?front_digital:front):rear;const struct ack_reg *r=s->regs;
 for(unsigned i=0;i<s->size;i++)if(r[i].address!=addresses[i]||r[i].value>255||r[i].delay)return 0;
 if(r[0].value!=1||r[s->size-1].value!=0)return 0;
 unsigned f=profile?1:2;memset(out,0,sizeof(*out));out->register_count=s->size;
 out->frame_length=(r[f].value<<8)|r[f+1].value;
 out->coarse_lines=(r[f+2].value<<8)|r[f+3].value;
 out->analog_code=(r[f+4].value<<8)|r[f+5].value;
 out->integration_shift=profile?0:r[1].value;
 if(!out->coarse_lines||out->integration_shift>7||out->frame_length<out->coarse_lines+(profile?9u:20u)||
    (profile?(out->analog_code>240||(out->analog_code&15)):(out->analog_code>448)))return 0;
 for(unsigned i=0;i<4;i++){
  out->digital_code[i]=(profile&&s->size==8)?256:(r[f+6+i*2].value<<8)|r[f+7+i*2].value;
  if(out->digital_code[i]<256||out->digital_code[i]!=out->digital_code[0])return 0;
 }
 out->register_fnv=2166136261u;const uint8_t *p=(const void *)r;
 for(unsigned i=0;i<s->size*sizeof(*r);i++)out->register_fnv=(out->register_fnv^p[i])*16777619u;
 return 1;
}
#ifndef SENSOR_ACK_MODEL_TEST
#include "../talkman_diagpack.h"
TKD_WRITER(gAckDiag,"ack");
#endif
static void ack_log(const struct talkman_sensor_ack *a){
#ifndef SENSOR_ACK_MODEL_TEST
 /* W13 re16.diagpack: every completed CCI exposure write with its shift and time. */
 if(tkd_enabled()){
  struct tkd_sensor_ack r={a->profile,a->generation,a->sequence,a->register_count,a->frame_length,
   a->coarse_lines,a->integration_shift,a->analog_code,{0},a->monotonic_us};
  memcpy(r.digital_code,a->digital_code,sizeof(r.digital_code));
  tkd_write(&gAckDiag,TKD_SENSOR_ACK,a->sequence,&r,sizeof(r),NULL,0);
 }
 static uint32_t generation[2],reports[2];char value[PROP_VALUE_MAX]={0};
 __system_property_get("persist.camera.talkman.ackdiag",value);if(strcmp(value,"1"))return;
 pthread_mutex_lock(&ack_guard);if(generation[a->profile]!=a->generation){generation[a->profile]=a->generation;reports[a->profile]=0;}
 int report=reports[a->profile]++<16;pthread_mutex_unlock(&ack_guard);
 if(report)__android_log_print(4,"TalkmanSensorACK","KERNEL_WRITE_SUCCESS profile=%u generation=%u sequence=%u regs=%u coarse=%u FLL=%u shift=%u analogCode=%u digitalCode=%u registerFNV=%08x timeUs=%llu nativeReturn=0 applied_frame=false",a->profile,a->generation,a->sequence,a->register_count,a->coarse_lines,a->frame_length,a->integration_shift,a->analog_code,a->digital_code[0],a->register_fnv,(unsigned long long)a->monotonic_us);
#else
 (void)a;
#endif
}
static void ack_trace_other(int fd,uint32_t type,const struct ack_setting *setting){
#ifndef SENSOR_ACK_MODEL_TEST
 static unsigned count;char value[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.ackdiag",value);
 if(strcmp(value,"1")||__atomic_fetch_add(&count,1,__ATOMIC_RELAXED)>=32)return;
 char text[500]={0};unsigned cursor=0;
 if(setting&&setting->regs&&setting->size<=700){
  for(unsigned i=0;i<setting->size&&i<20;i++){
   struct ack_reg r=setting->regs[i];int n=snprintf(text+cursor,sizeof(text)-cursor," %04x=%04x/%u",r.address,r.value,r.delay);
   if(n<0||(unsigned)n>=sizeof(text)-cursor)break;cursor+=n;
  }
 }
 __android_log_print(4,"TalkmanSensorACK","INVALIDATING_NATIVE_WRITE fd=%d cfg=%u count=%u addrType=%u dataType=%u delay=%u regs=%s",fd,type,setting?setting->size:0,setting?setting->addr_type:0,setting?setting->data_type:0,setting?setting->delay:0,text);
#else
 (void)fd;(void)type;(void)setting;
#endif
}
static void ack_trace_seq(int fd,const void *pointer){
#ifndef SENSOR_ACK_MODEL_TEST
 static unsigned count;char value[PROP_VALUE_MAX]={0};__system_property_get("persist.camera.talkman.ackdiag",value);
 if(strcmp(value,"1")||__atomic_fetch_add(&count,1,__ATOMIC_RELAXED)>=16||!pointer)return;
 const struct ack_seq_setting *s=pointer;if(!s->regs||!s->size||s->size>256)return;
 for(unsigned j=0;j<s->size&&j<4;j++){
  const struct ack_seq_reg *r=s->regs+j;char data[65]={0};unsigned n=r->size<32?r->size:32;
  for(unsigned i=0;i<n;i++)snprintf(data+i*2,3,"%02x",r->data[i]);
  __android_log_print(4,"TalkmanSensorACK","INVALIDATING_NATIVE_SEQ fd=%d count=%u addrType=%u delay=%u index=%u address=%04x length=%u data=%s",fd,s->size,s->addr_type,s->delay,j,r->address,r->size,data);
 }
#else
 (void)fd;(void)pointer;
#endif
}
/* Pinned Clark's only observed sequential AE-adjacent write is two IMX230
 * colour-gain pairs, not020e sensor exposure DG. The manufacturer's retained
 * imx230_awb_gain source independently identifies0b90/92 as R/B WB gains.
 * No other sequential shape/address is allowed to retain exposure evidence. */
static int ack_wb_only(unsigned profile,const void *pointer){
 if(profile||!pointer)return 0;const struct ack_seq_setting *s=pointer;
 if(!s->regs||s->size!=2||s->addr_type!=2||s->delay)return 0;
 return s->regs[0].address==0x0b90&&s->regs[0].size==2&&s->regs[1].address==0x0b92&&s->regs[1].size==2;
}
#include "cci_stamp.h"
static uint64_t cci_start(void)
{
#ifndef SENSOR_ACK_MODEL_TEST
    char value[PROP_VALUE_MAX];
    if (__system_property_get("persist.vendor.camera.talkman.re16.ccistamp",value)==1 &&
        value[0]=='1') return ack_now_us();
#endif
    return 0;
}

static void ack_observe_timed(int fd,unsigned long request,void *argument,int result,
                              uint32_t generation,uint64_t start_us){
 if(!ack_sensor_request(request))return;
 if(result){
  /* Failed calls can carry invalid pointers: never dereference the argument. */
  ack_invalidate(fd,generation,0);return;
 }
 if(!argument)return;const struct ack_cfg *cfg=argument;
 struct stat st;if(fstat(fd,&st)||!S_ISCHR(st.st_mode)){ack_invalidate(fd,generation,1);return;}
 if(cfg->type==8){
  /* GET_SENSOR_INFO: the native kernel response identifies the real sensor. */
  char name[32];memcpy(name,cfg->value.name,sizeof(name));if(!memchr(name,0,sizeof(name))){ack_forget_device(st.st_rdev,st.st_ino);return;}
  int profile=!strcmp(name,"mot_imx230")?0:!strcmp(name,"ducati")?1:-1;
  if(profile<0){ack_forget_device(st.st_rdev,st.st_ino);return;}
  pthread_mutex_lock(&ack_guard);struct ack_owner *o=ack_find(fd);
  ack_devices[profile]=(struct ack_device){1,st.st_rdev,st.st_ino};
  if(!o)for(unsigned i=0;i<16;i++)if(!ack_owners[i].valid){o=ack_owners+i;break;}
  if(o){if(o->valid)memset(ack_latest+o->profile,0,sizeof(ack_latest[0]));*o=(struct ack_owner){1,fd,profile,1,st.st_rdev,st.st_ino,ack_next_generation()};memset(ack_latest+profile,0,sizeof(ack_latest[0]));}
  pthread_mutex_unlock(&ack_guard);return;
 }
 pthread_mutex_lock(&ack_guard);struct ack_owner *owner=ack_find(fd);
 if(!owner||owner->generation!=generation){pthread_mutex_unlock(&ack_guard);return;}
 if(owner->dev!=st.st_rdev||owner->ino!=st.st_ino){memset(ack_latest+owner->profile,0,sizeof(ack_latest[0]));owner->valid=0;pthread_mutex_unlock(&ack_guard);return;}
 if(cfg->type==5||cfg->type==6){owner->generation=ack_next_generation();owner->active=cfg->type==5;memset(ack_latest+owner->profile,0,sizeof(ack_latest[0]));pthread_mutex_unlock(&ack_guard);return;}
 struct ack_owner o=*owner;pthread_mutex_unlock(&ack_guard);
 if(cfg->type==4){if(ack_wb_only(o.profile,cfg->value.setting))return;ack_trace_seq(fd,cfg->value.setting);}
 if(cfg->type!=2){if(cfg->type!=1&&cfg->type!=9){ack_trace_other(fd,cfg->type,NULL);ack_invalidate(fd,generation,0);}return;}
 if(!o.active)return;
 /* Copy the successful caller-owned table once, before decoding/publishing.
  * Kernel return already establishes the source pointer's native validity. */
 struct ack_setting copied={0};struct talkman_register_write registers[TALKMAN_REGISTER_COUNT_MAX]={0};
 if(!cfg->value.setting){ack_invalidate(fd,generation,0);return;}
 copied=*cfg->value.setting;
 /* A completed exposure table already ends with0104=0. The caller's
  * additional successful identical release does not change those values.
  * Hold-on, failures, other addresses or delayed writes still invalidate.
  * This does not publish or refresh any ACK, nor resurrect an invalid one. */
 if(copied.regs&&copied.size==1&&copied.addr_type==2&&copied.data_type==1&&!copied.delay&&
    copied.regs[0].address==0x0104&&!copied.regs[0].value&&!copied.regs[0].delay)return;

 if(!copied.regs||(o.profile?(copied.size!=8&&copied.size!=16):copied.size!=17)){ack_trace_other(fd,cfg->type,&copied);ack_invalidate(fd,generation,0);return;}
 memcpy(registers,copied.regs,copied.size*sizeof(registers[0]));copied.regs=registers;
 struct talkman_sensor_ack a;if(!ack_decode(o.profile,&copied,&a)){ack_trace_other(fd,cfg->type,&copied);ack_invalidate(fd,generation,0);return;}
 a.monotonic_us=ack_now_us();if(!a.monotonic_us)return;a.version=1;a.profile=o.profile;a.generation=o.generation;
 if(start_us){
  char buf[192];
  int sf=open("/sys/module/msm_sensor/parameters/talkman_cci_ack_last",O_RDONLY|O_CLOEXEC);
  if(sf>=0){
   ssize_t n=read(sf,buf,sizeof(buf)-1);
   close(sf);
   if(n>0){
    buf[n]=0;
    uint64_t us=cci_match_us(buf,&a,start_us);
    if(us) a.monotonic_us=us;
   }
  }
 }
 pthread_mutex_lock(&ack_guard);owner=ack_find(fd);
 if(!owner||owner->generation!=o.generation||!owner->active){pthread_mutex_unlock(&ack_guard);return;}
 const struct talkman_sensor_ack *prev=ack_latest+o.profile;
 if(prev->generation!=a.generation || prev->analog_code!=a.analog_code ||
    prev->digital_code[0]!=a.digital_code[0] || prev->register_count!=a.register_count)
  gain_since[o.profile]=a.monotonic_us;
 if(!++ack_sequences[o.profile])++ack_sequences[o.profile];a.sequence=ack_sequences[o.profile];ack_latest[o.profile]=a;
 memcpy(ack_tables[o.profile],registers,sizeof(registers));
 pthread_mutex_unlock(&ack_guard);ack_log(&a);
}
#ifdef SENSOR_ACK_MODEL_TEST
static inline void ack_observe(int fd,unsigned long request,void *arg,int rc,uint32_t gen){
 ack_observe_timed(fd,request,arg,rc,gen,0);
}
#endif
__attribute__((visibility("default")))
int talkman_sensor_ack_latest_v1(unsigned p,uint64_t s,uint64_t n,uint64_t age,struct talkman_sensor_ack *out){
 if(!out)return 1;memset(out,0,sizeof(*out));if(p>1||!age||age>32000000u)return 1;
 pthread_mutex_lock(&ack_guard);struct talkman_sensor_ack a=ack_latest[p];struct ack_owner owner={0};
 for(unsigned i=0;i<16;i++)if(ack_owners[i].valid&&ack_owners[i].active&&ack_owners[i].profile==(int)p&&ack_owners[i].generation==a.generation)owner=ack_owners[i];pthread_mutex_unlock(&ack_guard);
 if(a.version!=1||!a.sequence||!a.monotonic_us||a.monotonic_us<s||n<a.monotonic_us||n-a.monotonic_us>age)return 2;
 struct stat st;if(!owner.valid||fstat(owner.fd,&st)||st.st_rdev!=owner.dev||st.st_ino!=owner.ino)return 2;
 *out=a;return 0;
}
__attribute__((visibility("default")))
int talkman_sensor_ack_registers_v2(unsigned p,uint64_t s,uint64_t n,struct talkman_sensor_ack_registers *out){
 if(!out)return 1;memset(out,0,sizeof(*out));if(p>1||!s||n<s)return 1;
 pthread_mutex_lock(&ack_guard);struct talkman_sensor_ack a=ack_latest[p];struct ack_owner *owner=NULL;
 for(unsigned i=0;i<16;i++)if(ack_owners[i].valid&&ack_owners[i].active&&ack_owners[i].profile==(int)p&&ack_owners[i].generation==a.generation)owner=ack_owners+i;
 struct stat st;
 int valid=a.version==1&&a.sequence&&a.monotonic_us>=s&&a.monotonic_us<=n&&owner&&
  !fstat(owner->fd,&st)&&S_ISCHR(st.st_mode)&&st.st_rdev==owner->dev&&st.st_ino==owner->ino;
 if(valid){out->version=2;out->ack=a;memcpy(out->registers,ack_tables[p],sizeof(out->registers));}
 pthread_mutex_unlock(&ack_guard);return valid?0:2;
}
__attribute__((visibility("default")))
int tlio0(int fd,unsigned long request,void *argument){
 if(!ack_sensor_request(request))return ioctl(fd,(int)request,argument);
 int saved=errno;uint32_t generation=ack_prepare(fd);uint64_t begin=cci_start();errno=saved;
 int result=ioctl(fd,(int)request,argument);saved=errno;
 ack_observe_timed(fd,request,argument,result,generation,begin);errno=saved;return result;
}

/* Called on the existing IFACE dequeue thread only with dngregs enabled.
 * No disk operation under the sensor lock. Reject dual active sensors, old
 * device handles, 8-word programs without DG and writes newer than the IRQ. */
__attribute__((visibility("default")))
void talkman_dng_pix_v1(uint32_t frame,uint64_t epoch_us)
{
 static struct dng_sequence history[2];
 static int files[2]={-1,-1};
 static int sof_files[2]={-1,-1};
 static uint32_t last_sof_gen[2], last_sof_seq[2], stable_sof_frames[2];
 static uint32_t last_sof_frame[2];
 static uint64_t last_sof_epoch_us[2];
 static pthread_mutex_t writer=PTHREAD_MUTEX_INITIALIZER;
 struct dng_frame sample;
 struct arc_sof_ack_entry sof_entries[2];
 unsigned sof_count=0;
#ifndef SENSOR_ACK_MODEL_TEST
 char pv[PROP_VALUE_MAX]={0};
 const int dng_on=__system_property_get(DNG_FRAME_PROP,pv)==1&&pv[0]=='1';
 const int win1to1_on=__system_property_get(ARC_WIN1TO1_PROP,pv)==1&&pv[0]=='1';
#else
 const int dng_on=1;
 const int win1to1_on=0;
#endif
 if(!dng_on&&!win1to1_on)return;
 pthread_mutex_lock(&writer);
 pthread_mutex_lock(&ack_guard);
 int camera=-1;
 for(unsigned i=0;i<2;i++){
  const struct talkman_sensor_ack *a=ack_latest+i;
  if(!a->sequence)continue;
  if(camera!=-1){camera=-1;break;}
  camera=(int)i;
 }
 int ready=0;
 if(camera>=0){
  const struct talkman_sensor_ack *a=ack_latest+camera;
  for(unsigned i=0;i<16;i++){
   const struct ack_owner *o=ack_owners+i;
   struct stat st;
   if(!o->valid||!o->active||o->profile!=camera||o->generation!=a->generation||
      fstat(o->fd,&st)||st.st_rdev!=o->dev||st.st_ino!=o->ino)continue;
   if(dng_on&&a->register_count==(camera?16u:17u)&&!a->integration_shift&&a->monotonic_us<=epoch_us)
    ready=dng_observe(history+camera,&sample,camera,frame,epoch_us,gain_since[camera],
          a->generation,a->sequence,a->analog_code,a->digital_code[0],a->coarse_lines);
   if(win1to1_on&&a->register_count==(camera?16u:17u)&&a->integration_shift<=7u&&
      a->monotonic_us&&a->monotonic_us<=epoch_us){
    const int changed=(a->generation!=last_sof_gen[camera]||a->sequence!=last_sof_seq[camera]);
    const uint32_t delta=frame-last_sof_frame[camera];
    const int advanced=!changed&&delta&&delta<=INT32_MAX&&epoch_us>last_sof_epoch_us[camera];
    if(changed||advanced){
     last_sof_frame[camera]=frame;
     last_sof_epoch_us[camera]=epoch_us;
    }
    if(changed){
     last_sof_gen[camera]=a->generation;
     last_sof_seq[camera]=a->sequence;
     stable_sof_frames[camera]=0;
    }else if(advanced&&stable_sof_frames[camera]<ARC_SOF_PIPELINE_DELAY){
     ++stable_sof_frames[camera];
    }
    struct arc_sof_ack_entry base={
     .magic=ARC_SOF_ACK_MAGIC,.camera=(uint32_t)camera,.latched_frame=0,
     .ack_sof_frame=frame,.generation=a->generation,.sequence=a->sequence,
     .analog_code=a->analog_code,.digital_code=a->digital_code[0],
     .coarse_lines=a->coarse_lines,.integration_shift=a->integration_shift,
     .ack_us=a->monotonic_us,.epoch_us=epoch_us,.checksum=0
    };
    /* N+2 hardware pipeline delay: new write latches at frame+2 (covers AE ramps & shifts). */
    struct arc_sof_ack_entry future=base;
    future.latched_frame=frame+ARC_SOF_PIPELINE_DELAY;
    future.checksum=arc_sof_ack_checksum(&future);
    sof_entries[sof_count++]=future;
    /* Once stable for >=2 SOFs, current frame also reflects this exact write. */
    if(advanced&&stable_sof_frames[camera]>=ARC_SOF_PIPELINE_DELAY){
     struct arc_sof_ack_entry cur=base;
     cur.latched_frame=frame;
     cur.checksum=arc_sof_ack_checksum(&cur);
     sof_entries[sof_count++]=cur;
    }
   }
   break;
  }
 }
 pthread_mutex_unlock(&ack_guard);
 if(ready){
  int *fd=files+camera;
  if(*fd<0)*fd=open(dng_frame_path(camera),O_WRONLY|O_CREAT|O_TRUNC|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC,0644);
  if(*fd<0||pwrite(*fd,&sample,sizeof sample,(frame%DNG_FRAME_SLOTS)*sizeof sample)!=(ssize_t)sizeof sample){
#ifndef SENSOR_ACK_MODEL_TEST
   static unsigned errors;
   if(errors++<3)__android_log_print(5,"TalkmanSensorACK","DNG_PIX write failed errno=%d",errno);
#endif
   if(*fd>=0){close(*fd);*fd=-1;}
  }
 }
 if(sof_count&&camera>=0){
  /* NOT 1:1 with Windows. PIX epoch is not the RAW sensor timestamp. */
  unsigned k=0;
  while(k<sof_count&&fb_publish(camera,FB_SOF,sof_entries[k].latched_frame,
        0,epoch_us,&sof_entries[k],sizeof(sof_entries[k])))++k;
  int *sfd=sof_files+camera;
  if(k<sof_count&&*sfd<0)*sfd=open(arc_sof_ack_path(camera),O_WRONLY|O_CREAT|O_TRUNC|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC,0644);
  for(;k<sof_count&&*sfd>=0;++k){
   off_t off=(off_t)(sof_entries[k].latched_frame%ARC_SOF_ACK_SLOTS)*(off_t)sizeof(sof_entries[k]);
   if(pwrite(*sfd,&sof_entries[k],sizeof(sof_entries[k]),off)!=(ssize_t)sizeof(sof_entries[k])){
    close(*sfd);*sfd=-1;
   }
  }
 }
 pthread_mutex_unlock(&writer);
}

#include "sensor_temperature.inc"
#include "native_roi_observer.inc"

/* The import rewrite always introduces tlit0 and tlcl0 together. The old
 * tlio0 import remains observation-only, even if the property is set. */
__attribute__((visibility("default")))
int tlit0(int fd, unsigned long request, void *argument)
{
    if (!ack_sensor_request(request) && request != TEMP_SENSOR_RELEASE &&
        request != TEMP_SENSOR_SHUTDOWN)
        return tlio0(fd, request, argument);

    int saved = errno;
    pthread_mutex_lock(&temp_guard);
    const int temperature = temp_enabled();
    if (!temperature)
        temp_disable();
    const uint32_t generation = temperature || ack_sensor_request(request)
            ? ack_prepare(fd) : 0;
    const int rear = (temperature || roi_tables.start) && temp_is_rear(fd, generation);
    if (temperature && !ack_sensor_request(request) && fd == temp_fd)
        temp_stop("native-release");
    const uint64_t begin = cci_start();
    errno = saved;
    const int result = ioctl(fd, (int)request, argument);
    saved = errno;
    ack_observe_timed(fd, request, argument, result, generation, begin);
    if (temperature)
        temp_observe(fd, request, argument, result, rear);
    if (roi_tables.start)
        roi_observe(fd, request, argument, result, rear);
    pthread_mutex_unlock(&temp_guard);
    errno = saved;
    return result;
}

#ifndef TALKMAN_TEMP_TEST
#define TEMP_CLOSE close
#else
#define TEMP_CLOSE mock_close
#endif

__attribute__((visibility("default")))
int tlcl0(int fd)
{
    int saved = errno;
    pthread_mutex_lock(&temp_guard);
    if (fd == temp_fd)
        temp_stop("close");
    if (fd == roi_fd)
        roi_forget();
    errno = saved;
    int result = TEMP_CLOSE(fd);
    saved = errno;
    pthread_mutex_unlock(&temp_guard);
    errno = saved;
    return result;
}
