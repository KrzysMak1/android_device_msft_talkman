/* Standalone LLF executable adapted from the local hdr-framework/test_hdr_framework.c.
 * Original ARC on captured RAWs with the owner's local DCC and NVM. */
#define PRIVATE_FAST_CRT 1
#define PRIVATE_D3D11 1
#define PRIVATE_D3D11_GLES 1
#define ORIGINAL_PRIVATE_GPU 1
#define PRIVATE_ICAROS_EMBEDDED
#define PRIVATE_FRONT_GUARD_PROBE 1
#define PRIVATE_ALLOCATION_HISTORY_CAPACITY 65536u
#define PRIVATE_ALLOCATION_DIAGNOSTICS 1
#define WIN_PRIVATE_HANDLE_HISTORY_CAPACITY 512u
#if defined(ORIGINAL_PRIVATE_DNG_OUTPUT) && ORIGINAL_PRIVATE_DNG_OUTPUT
#define PRIVATE_SIGNAL_SAFE_ALLOCATION_VIEW 1
#endif
#include "test_icaros_math.c"
#include <signal.h>
/* talkman_arc_protocol.h word 8: EV marker 0xE5, bits 12..15 = 2..15 -> Windows AwbMode+1 (R10), ISO then 12-bit */
#define W8_AWB(w) ((((w)>>24)==0xE5u&&(((w)>>12)&0xfu)>=2u)?(int)(((w)>>12)&0xfu)-1:-1)
#define W8_ISO(w) (W8_AWB(w)>=0?(w)&0x0fffu:(w)&0xffffu)
#ifndef ORIGINAL_PRIVATE_FRAME_COUNT
#define ORIGINAL_PRIVATE_FRAME_COUNT 2u
#define ORIGINAL_PRIVATE_MULTIFRAME_MODE 9u
#define ORIGINAL_PRIVATE_PIPE "LowLightFusion"
#endif
#ifndef ORIGINAL_PRIVATE_DNG_OUTPUT
#define ORIGINAL_PRIVATE_DNG_OUTPUT 0
#endif
#ifndef ORIGINAL_PRIVATE_APERTURE_FIXTURE_CENTI
#define ORIGINAL_PRIVATE_APERTURE_FIXTURE_CENTI 512
#endif
#if ORIGINAL_PRIVATE_APERTURE_FIXTURE_CENTI < 1 || ORIGINAL_PRIVATE_APERTURE_FIXTURE_CENTI > 32767
#error Unsupported software-only aperture fixture
#endif
#ifndef ORIGINAL_PRIVATE_SCENE_FIXTURE
#define ORIGINAL_PRIVATE_SCENE_FIXTURE 0
#endif
#if ORIGINAL_PRIVATE_DNG_OUTPUT
#include "private_dng_alignment.h"
#endif
typedef uintptr_t(*framework_f2)(uintptr_t,uintptr_t);
typedef uintptr_t(*framework_f7)(uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
static uint8_t *input_file(const char *path,size_t *bytes){
 FILE *f=fopen(path,"rb");if(!f||fseek(f,0,SEEK_END))return NULL;long n=ftell(f);if(n<=0||n>64000000||fseek(f,0,SEEK_SET))return NULL;
 uint8_t *p=malloc(n);if(!p||fread(p,n,1,f)!=1||fclose(f))return NULL;*bytes=n;return p;
}
int main(int argc,char **argv){
 int debug=argc>=7&&!strcmp(argv[argc-1],"--debug");const char *factory_file=argc>=7&&strcmp(argv[6],"--debug")?argv[6]:NULL;
 int real_raw=argc-debug==7+(int)ORIGINAL_PRIVATE_FRAME_COUNT&&factory_file;
 if(!real_raw&&argc!=6+(factory_file!=NULL)+debug)return 64;alarm(debug?180:(real_raw?300:60));setvbuf(stdout,NULL,_IONBF,0);
 struct rlimit limit={512u*1024*1024,512u*1024*1024};if(setrlimit(RLIMIT_AS,&limit))return 65;
 if(map_extra(argv[1],ICAROS_BASE,ICAROS_SIZE,ICAROS_FNV)||map_extra(argv[2],CRT_BASE,CRT_SIZE,CRT_FNV))return 66;
 for(unsigned i=0;i<sizeof(extra_imports)/sizeof(extra_imports[0]);i++)*(uintptr_t *)extra_imports[i].slot=resolve_extra(extra_imports+i);
 protect_extra(ICAROS_BASE,ICAROS_SIZE,icaros_sections,sizeof(icaros_sections)/sizeof(icaros_sections[0]));protect_extra(CRT_BASE,CRT_SIZE,crt_sections,sizeof(crt_sections)/sizeof(crt_sections[0]));
#if ORIGINAL_PRIVATE_DNG_OUTPUT
 if(private_dng_install_alignment())return 110;
#endif
 if(debug){puts("PRIVATE_WHOLE_HDR_DEBUG_READY no_camera_access=true");raise(SIGSTOP);}
 size_t dcc_bytes=0,nvm_bytes=0;uint8_t *dcc=input_file(argv[3],&dcc_bytes),*nvm=input_file(argv[4],&nvm_bytes);if(!dcc||!nvm)return 67;
 size_t factory_bytes=0;uint8_t *factory_data=NULL;uintptr_t factory=0;
 if(factory_file){factory_data=input_file(factory_file,&factory_bytes);factory=FN(f0,0x100bb7e0)();if(!factory_data||!factory)return 94;
  uint32_t imported=FN(f5,0x100bc748)(factory,(uintptr_t)factory_data,factory_bytes,0,0);
  printf("ORIGINAL_FACTORY_FE9D_IMPORT status=%08x bytes=%u\n",imported,(unsigned)factory_bytes);if(imported)return 95;}
 uintptr_t engine=0;if(FN(f1,0x100b7964)((uintptr_t)&engine)||!engine)return 68;
 uintptr_t arc_config=0;
#ifdef ORIGINAL_PRIVATE_GPU
 /* Windows LumiaDeviceMFT CProcessor_Farc::InitializeArc: Arc.Config.ThreadPriority=1,
  * GPU device for the *_Gpu pipes through Arc.GpuAlgPipe. */
 {arc_config=FN(f0,0x100bb7e0)();uintptr_t cfg=0,gpu=0;if(!arc_config)return 120;
  if(FN(f3,0x100bba90)(arc_config,(uintptr_t)"Arc.Config",(uintptr_t)&cfg)||!cfg||FN(f3,0x100bfe0c)(cfg,(uintptr_t)"ThreadPriority",1))return 121;
  if(FN(f3,0x100bba90)(arc_config,(uintptr_t)"Arc.GpuAlgPipe",(uintptr_t)&gpu)||!gpu||
     FN(f3,0x100bfdb8)(gpu,(uintptr_t)"InitializeDevice",1)||FN(f3,0x100bfdb8)(gpu,(uintptr_t)"InitializeShaders",1))return 122;}
#endif
 uint32_t status=FN(framework_f2,0x100b7c98)(engine,arc_config);printf("ORIGINAL_ENGINE_INIT status=%08x gpu=%d\n",status,arc_config!=0);if(status)return 69;
 uintptr_t tuning=FN(f0,0x100bfca0)();if(!tuning)return 70;
 if(FN(f3,0x100c034c)(tuning,(uintptr_t)"CameraId",(uintptr_t)"private-original")||
    FN(f5,0x100c03ac)(tuning,(uintptr_t)"CDCC",(uintptr_t)dcc,dcc_bytes,0x10000)||
    FN(f5,0x100c03ac)(tuning,(uintptr_t)"NVM",(uintptr_t)nvm,nvm_bytes,0x20000)||FN(f3,0x100b7e0c)(engine,tuning,0))return 71;
 status=FN(f3,0x100b7f4c)(engine,(uintptr_t)ORIGINAL_PRIVATE_PIPE,0);printf("ORIGINAL_WHOLE_HDR_HAS_PIPE name=%s status=%08x\n",ORIGINAL_PRIVATE_PIPE,status);if(status)return 72;
 uintptr_t pools[3]={0};uint16_t *raw[3]={0};uint32_t priorities[3]={0,1,2};
 /* Explicit consumed-fields SOFTWARE fixture for original Write_Task.
  * NOT a fabricated production Get3ABracketingResults or policy output. */
 uint32_t bracket[13]={0};bracket[3]=ORIGINAL_PRIVATE_FRAME_COUNT;bracket[4]=(uintptr_t)priorities;
 unsigned width=640,height=480,stride=width*2,bits=10,bayer=1;
 uint8_t *packets[3]={0};size_t packet_bytes[3]={0};
 if(real_raw)for(unsigned n=0;n<ORIGINAL_PRIVATE_FRAME_COUNT;n++){
  packets[n]=input_file(argv[7+n],&packet_bytes[n]);if(!packets[n]||packet_bytes[n]<56)return 100;
  const uint32_t *h=(const uint32_t *)packets[n];uint64_t timestamp;memcpy(&timestamp,packets[n]+40,8);
  if(h[0]!=0x5741524cu||h[1]!=2||h[2]<512||h[3]<512||h[2]>8192||h[3]>8192||h[4]<h[2]*2||h[4]%2||h[5]<8||h[5]>16||h[6]<1||h[6]>4||!h[7]||!timestamp||h[12]<256||h[12]>65535||h[13]<256||h[13]>65535||
    (uint64_t)h[4]*h[3]!=h[9]||(uint64_t)h[9]+56!=packet_bytes[n])return 101;
  if(!n){width=h[2];height=h[3];stride=h[4];bits=h[5];bayer=h[6];}
  if(h[2]!=width||h[3]!=height||h[4]!=stride||h[5]!=bits||h[6]!=bayer)return 102;
  printf("REAL_TIMESTAMP_RAW_SOURCE frame=%u width=%u height=%u stride=%u bayer=%u exposure_us=%u AGQ8=%u DGQ8=%u timestamp=%llu data_fnv=%08x sensor_applied_frame=false\n",n,width,height,stride,bayer,h[7],h[12],h[13],(unsigned long long)timestamp,fnv(packets[n]+56,h[9]));
 }
 const size_t bytes=(size_t)stride*height;
 unsigned written_outputs=0,zoom_w=0,zoom_h=0,lowres_done=0;
 for(unsigned n=0;n<ORIGINAL_PRIVATE_FRAME_COUNT;n++){
  pools[n]=factory?((f1)*(uintptr_t *)(*(uintptr_t *)factory+0x38))(factory):FN(f0,0x100bb7e0)();uintptr_t image=0,task=0;
  if(!pools[n]||FN(f3,0x100bba90)(pools[n],(uintptr_t)"Image",(uintptr_t)&image)||
     FN(f3,0x100bba90)(pools[n],(uintptr_t)"Arc.Task",(uintptr_t)&task))return 73;
  if(FN(f5,0x101e13bc)(task,ORIGINAL_PRIVATE_MULTIFRAME_MODE,ORIGINAL_PRIVATE_FRAME_COUNT,n,(uintptr_t)bracket))return 74;
  /* R09: Windows hands the exposure compensation to ARC as the Run3AAndLSCA task setting
   * "Settings.EvShift" (float EV; read at Icaros 0x10103b9a, makernote 003_Run3AAndLSCA/EvShift =
   * EXIF ExposureBias on Windows photos). Packet word 8: bits 24..31 = 0xE5 marker, 16..23 = EV in
   * 1/6 steps (signed), 0..15 = ISO. CKurreStash::SetValue_Real32 (0x100bfebc) takes the float in s0. */
  if(real_raw&&n==0){const uint32_t w8=((const uint32_t *)packets[0])[8];
   if((w8>>24)==0xE5u){typedef uintptr_t __attribute__((pcs("aapcs-vfp")))(*fsetr32)(uintptr_t,uintptr_t,float);
    float ev=(float)(int8_t)((w8>>16)&0xffu)/6.0f;
    if(FN(fsetr32,0x100bfebc)(task,(uintptr_t)"Settings.EvShift",ev))return 125;
    printf("ARC_EV_SHIFT ev=%.3f\n",(double)ev);
    /* R10: Windows WB preset -> Run3AAndLSCA "Settings.AwbMode" (makernote type 6, same typed setter as
     * ProcessingComplexityLevel; read at Icaros 0x10103b24 via the +0x84 getter, default 0 = auto). */
    {int awb=W8_AWB(w8);if(awb>=1){if(FN(f3,0x100bfe0c)(task,(uintptr_t)"Settings.AwbMode",(uintptr_t)awb))return 131;
     printf("ARC_AWB_MODE %d\n",awb);}}}}
#ifdef ORIGINAL_PRIVATE_GPU
  /* Windows CProcessor_Farc::ConfigureArc: ProcessingComplexityLevel=30, UseGpuAcceleration=1. */
  /* TALKMAN_ARC_COMPLEXITY overrides for the A/B test against Windows (Windows makernotes record
   * Arc.Task/ProcessingComplexityLevel=0 in 128/128 photos, LumiaDeviceMFT sets 30 at 1000c1a6). */
  {const char *e=getenv("TALKMAN_ARC_COMPLEXITY");unsigned level=e?(unsigned)atoi(e):30u;
   if(FN(f3,0x100bfe0c)(task,(uintptr_t)"ProcessingComplexityLevel",level)||FN(f3,0x100bfdb8)(task,(uintptr_t)"UseGpuAcceleration",1))return 123;
   if(!n&&e)printf("ARC_COMPLEXITY %u\n",level);}
#else
  {const char *e=getenv("TALKMAN_ARC_COMPLEXITY");if(e&&FN(f3,0x100bfe0c)(task,(uintptr_t)"ProcessingComplexityLevel",(uintptr_t)atoi(e)))return 124;}
#endif
  if(ORIGINAL_PRIVATE_DNG_OUTPUT){
   /* Original1019d0e0 and101aed70 consume this explicit output request.
    * The DNG encoder, matrices and profile still come from the original code
    * and matching DCC/NVM; none are supplied or approximated here. */
   uintptr_t outputs=0;if(FN(f3,0x100bba90)(pools[n],(uintptr_t)"Arc.Outputs",(uintptr_t)&outputs)||!outputs)return 108;
   if(FN(f3,0x100bfe80)(outputs,(uintptr_t)"OutputCount",1)||
      FN(f3,0x100c034c)(outputs,(uintptr_t)"Output[0].FrameOutputType",(uintptr_t)"DNG"))return 109;
  }
  if(factory&&ORIGINAL_PRIVATE_FRAME_COUNT==3){
   /* Explicit PRIVATE requested output. These are operation fields consumed
    * by101614b2/101614e4/10161538, not invented image-calibration values. */
   uintptr_t request=0;if(FN(f3,0x100bba90)(pools[n],(uintptr_t)"Arc.HDR_ArcSoft",(uintptr_t)&request)||!request)return 97;
   /* R14: TALKMAN_HDR_CONFIG=Artistic renders Arc.HDR_ArcSoft.Config[Artistic] (Windows .nar ArtisticHDR);
    * any other value keeps Natural. Factory FE9D carries both configs. */
   const char *cfg=getenv("TALKMAN_HDR_CONFIG");int art=cfg&&!strcmp(cfg,"Artistic");
   if(FN(f3,0x100bfe80)(request,(uintptr_t)"FrameCount",1)||
      FN(f3,0x100c034c)(request,(uintptr_t)"Frame[0].Name",(uintptr_t)(art?"HDR.Artistic":"HDR.Natural"))||
      FN(f3,0x100c034c)(request,(uintptr_t)"Frame[0].Config",(uintptr_t)(art?"Artistic":"Natural")))return 98;
   if(!n)printf("ARC_HDR_CONFIG %s\n",art?"Artistic":"Natural");
  }
  /* R17: Windows zoom through the original ARC scaler, exactly as LumiaDeviceMFT CProcessor_Farc
   * (1000c24a..1000c66e): Arc.Outputs[LowRes].SaveOutput=1; Arc.Scaler FrameCount=1, Frame[0].Name/Config
   * "LowRes", TargetWidth/Height (int32), ZoomFactor (real32); Arc.Scaler.Config[LowRes] OutputWidth/Height,
   * ZoomFactor. TALKMAN_ARC_ZOOM="zoom,width,height"; the LowRes output is written as lowres.bin. */
  {const char *zs=getenv("TALKMAN_ARC_ZOOM");float z=0;unsigned tw=0,th=0;
   if(zs&&sscanf(zs,"%f,%u,%u",&z,&tw,&th)==3&&z>=1.0f&&z<=8.0f&&tw>=64&&th>=64&&tw<=8192&&th<=8192){
    typedef uintptr_t __attribute__((pcs("aapcs-vfp")))(*fsetr32z)(uintptr_t,uintptr_t,float);
    uintptr_t outs=0,sc=0,cfg=0;
    if(FN(f3,0x100bba90)(pools[n],(uintptr_t)"Arc.Outputs[LowRes]",(uintptr_t)&outs)||!outs||
       FN(f3,0x100bfdb8)(outs,(uintptr_t)"SaveOutput",1))return 127;
    if(FN(f3,0x100bba90)(pools[n],(uintptr_t)"Arc.Scaler",(uintptr_t)&sc)||!sc||
       FN(f3,0x100bfe80)(sc,(uintptr_t)"FrameCount",1)||
       FN(f3,0x100c034c)(sc,(uintptr_t)"Frame[0].Name",(uintptr_t)"LowRes")||
       FN(f3,0x100c034c)(sc,(uintptr_t)"Frame[0].Config",(uintptr_t)"LowRes")||
       FN(f3,0x100bfe0c)(sc,(uintptr_t)"TargetWidth",tw)||FN(f3,0x100bfe0c)(sc,(uintptr_t)"TargetHeight",th))return 128;
    if(FN(f3,0x100bba90)(pools[n],(uintptr_t)"Arc.Scaler.Config[LowRes]",(uintptr_t)&cfg)||!cfg||
       FN(f3,0x100bfe0c)(cfg,(uintptr_t)"OutputWidth",tw)||FN(f3,0x100bfe0c)(cfg,(uintptr_t)"OutputHeight",th)||
       FN(fsetr32z,0x100bfebc)(cfg,(uintptr_t)"ZoomFactor",z)||FN(fsetr32z,0x100bfebc)(sc,(uintptr_t)"ZoomFactor",z))return 129;
    if(!n)printf("ARC_ZOOM factor=%.4f target=%ux%u\n",(double)z,tw,th);
    zoom_w=tw;zoom_h=th;}}
  const uint32_t *actual=real_raw?(const uint32_t *)packets[n]:NULL;
  const char *keys[]={"Width","Height","Stride","BitDepth","BayerOrder","R.AEC.ExposureTimeUs"};uint32_t values[]={width,height,stride,bits,bayer,actual?actual[7]:10000u>>n};
  for(unsigned i=0;i<6;i++)if(FN(f3,0x100bfe80)(image,(uintptr_t)keys[i],values[i]))return 75;
  /* R19: Windows DNG tags Make/Model/UniqueCameraModel (Icaros 100b69e8 copies these string fields into
   * TIFF 0x10F/0x110/0xC614 when present; the Windows driver supplies them). TALKMAN_DNG_MAKE / _MODEL. */
  {const char *mk=getenv("TALKMAN_DNG_MAKE"),*md=getenv("TALKMAN_DNG_MODEL");
   if(mk&&md){static char ucm[96];snprintf(ucm,sizeof ucm,"%s %s",mk,md);
    if(FN(f3,0x100c034c)(image,(uintptr_t)"Make",(uintptr_t)mk)||FN(f3,0x100c034c)(image,(uintptr_t)"Model",(uintptr_t)md)||
       FN(f3,0x100c034c)(image,(uintptr_t)"UniqueCameraModel",(uintptr_t)ucm))return 131;}}
  if(FN(f3,0x100c034c)(image,(uintptr_t)"CameraId",(uintptr_t)"private-original")||
     FN(f3,0x100bfe64)(image,(uintptr_t)"R.AEC.AnalogGain",actual?actual[12]:256)||FN(f3,0x100bfe64)(image,(uintptr_t)"R.AEC.DigitalGainSensor",actual?actual[13]:256))return 76;
  if(FN(f3,0x100bfe48)(image,(uintptr_t)"R.AEC.FlashPower",0))return 116;
  /* Windows frame inputs (makernote AEC.Results of every Windows photo, 21.11.2026): ISOValue, Aperture
   * (rear 190, front 240), DigitalGainISPPreStats (ISP gain above ISO 400: 1024 at ISO 1600, 2048 at 3200)
   * and FlashPower. Opt-in (TALKMAN_ARC_INPUTS=1 from the service) until compared on the phone.
   * Same typed setters as the DNG fixture below (getter types proven at 1019d9c0..1019da78). */
  if(real_raw&&getenv("TALKMAN_ARC_INPUTS")){
   const uint32_t *hh=(const uint32_t *)packets[n];unsigned isp=256;
   const char *l=getenv("TALKMAN_ISP_DG_Q8");if(l){for(unsigned k=0;k<n&&l;k++){l=strchr(l,',');if(l)l++;}if(l){unsigned v=(unsigned)atoi(l);if(v>=256&&v<=65535)isp=v;}}
   if((W8_ISO(hh[8])&&FN(f3,0x100bfe0c)(image,(uintptr_t)"R.AEC.ISOValue",W8_ISO(hh[8])))|| /* 0 = not known (HAL-supplied gains) */
      FN(f3,0x100bfdf0)(image,(uintptr_t)"R.AEC.Aperture",width==5344?190:240)||
      FN(f3,0x100bfe64)(image,(uintptr_t)"R.AEC.DigitalGainISPPreStats",isp))return 126;
   /* Sensor temperature: Windows LumiaDeviceMFT CProcessor_Run3a sets Image "NIPA.SensorTemperature" (int32)
    * from the sensor register 0x013A (TEMP_SENS_OUTPUT, enabled by 0x0138=1; 30/30 Windows photos); Icaros
    * reads it next to BayerOrder (10150ae4). TALKMAN_SENSOR_TEMP = degrees C; absent = Icaros default 20. */
   const char *tc=getenv("TALKMAN_SENSOR_TEMP");int temp=tc?atoi(tc):-1000;
   if(tc&&temp>=-128&&temp<=127&&FN(f3,0x100bfe0c)(image,(uintptr_t)"NIPA.SensorTemperature",(uintptr_t)temp))return 130;
   if(!n)printf("ARC_INPUTS iso=%u aperture=%u isp_q8=%u temperature=%d\n",W8_ISO(hh[8]),width==5344?190u:240u,isp,tc?temp:20);
  }
  if(ORIGINAL_PRIVATE_DNG_OUTPUT&&!real_raw){
   /* Explicit SOFTWARE DNG fixture only. These are not measured gains,
    * factory ISO/aperture claims or a permitted fallback for actual RAWs.
    * Getter types are proven at original1019d9c0..1019da78. */
   if(FN(f3,0x100bfe64)(image,(uintptr_t)"R.AEC.DigitalGainISPPreStats",256)||
      FN(f3,0x100bfdf0)(image,(uintptr_t)"R.AEC.Aperture",ORIGINAL_PRIVATE_APERTURE_FIXTURE_CENTI)||
      FN(f3,0x100bfe0c)(image,(uintptr_t)"R.AEC.ISOValue",200)||
      FN(f3,0x100bfe48)(image,(uintptr_t)"R.AEC.FlashPower",0))return 113;
   puts("EXPLICIT_DNG_SOFTWARE_FIXTURE ISP_Q8=256 aperture_fixture_explicit_software=true ISO_fixture=200 flash_fixture=0 actual_capture_metadata=false");
  }
  raw[n]=private_aligned_malloc(bytes,32);if(!raw[n])return 77;
  if(real_raw){memcpy(raw[n],packets[n]+56,bytes);free(packets[n]);packets[n]=NULL;}
  else for(unsigned y=0;y<height;y++)for(unsigned x=0;x<width;x++){
   unsigned value=64+((64+x*512/width+((x*31+y*17)%29))>>n);
   if(ORIGINAL_PRIVATE_SCENE_FIXTURE){unsigned plane=((y&1)<<1)|(x&1);if(plane==1)value=64+(value-64)*3/2;else if(plane==2)value=64+(value-64)/2;}
   raw[n][y*width+x]=(uint16_t)value;
  }
 }
 uint8_t task[0xa70];memset(task,0xa5,sizeof(task));
 status=FN(f3,0x100b8084)(engine,(uintptr_t)task,pools[0]);printf("ORIGINAL_WHOLE_HDR_BEGIN status=%08x\n",status);if(status)return 78;
 for(unsigned n=0;n<ORIGINAL_PRIVATE_FRAME_COUNT;n++){
  status=FN(framework_f7,0x100b899c)(engine,(uintptr_t)task,(uintptr_t)raw[n],bytes,6,pools[n],1);
  uint32_t count=*(uint32_t *)(task+12);printf("ORIGINAL_WHOLE_HDR_FEED frame=%u status=%08x count=%u\n",n,status,count);
  printf("PRIVATE_ALLOCATION_USAGE entries=%u live_bytes=%u peak_bytes=%u largest=%u\n",private_memory_used,(unsigned)private_live_bytes,(unsigned)private_peak_bytes,(unsigned)private_largest_allocation);
  unsigned live_handles=0,critical_count=0;for(unsigned j=0;j<win_used;j++)if(!win_objects[j].closed)live_handles++;
  for(unsigned j=0;j<128;j++)if(win_criticals[j].key)critical_count++;
  printf("PRIVATE_OS_USAGE cumulative_handles=%u live_handles=%u live_criticals=%u last_error=%u\n",win_used,live_handles,critical_count,win_error);
  for(unsigned j=0xa60;j<sizeof(task);j++)if(task[j]!=0xa5)return 79;if(count>20)return 80;
  if(status)break;
  for(unsigned i=0;i<count;i++){
   const uint32_t *desc=(const uint32_t *)(task+0x10+i*0x84);uintptr_t data=0,metadata=0;
   if(desc[0]==4)continue;
   if(desc[0]!=2){fprintf(stderr,"UNEXPECTED_ORIGINAL_OUTPUT_STATE %u\n",desc[0]);return 90;}
   uint32_t reserve=FN(f5,0x100b9098)(engine,(uintptr_t)task,i,(uintptr_t)&data,(uintptr_t)&metadata);
   printf("ORIGINAL_WHOLE_HDR_RESERVE frame=%u index=%u status=%08x type=%u fmt=%u w=%u h=%u\n",n,i,reserve,desc[0],desc[1],desc[3],desc[4]);if(reserve)return 81;
   size_t output_bytes=FN(f1,0x100c488c)((uintptr_t)(desc+1));if(!data||!output_bytes||output_bytes>64000000)return 82;
   /* ARC service consumes the terminal full-resolution NV12 result. */
   if (n + 1 == ORIGINAL_PRIVATE_FRAME_COUNT && i == 0 &&
       (desc[1] != 23 || desc[3] != width || desc[4] != height ||
        output_bytes != (size_t)width * height * 3 / 2)) return 132;
   /* only the first output of the target size is LowRes (at 16 MP the full output has the same size) */
   char path[220];int lowres=zoom_w&&!lowres_done&&desc[3]==zoom_w&&desc[4]==zoom_h;if(lowres)lowres_done=1;
   if(lowres)snprintf(path,sizeof(path),"%s/lowres.bin",argv[5]);else snprintf(path,sizeof(path),"%s/frame%u-output%u.bin",argv[5],n,i);
   FILE *f=fopen(path,"wbx");if(!f||fwrite((void *)data,output_bytes,1,f)!=1||fclose(f))return 83;
   printf("ORIGINAL_WHOLE_HDR_PIXELS bytes=%u fnv=%08x\n",(unsigned)output_bytes,fnv((void *)data,output_bytes));
   /* ReserveOutput's metadata is borrowed until FreeOutput. Reject an
    * unexpected interface instead of guessing its serializer/layout. */
   if(!metadata||*(uintptr_t *)metadata!=0x102d7b98u)return 103;
   uint32_t metadata_size=FN(f1,0x100bc090)(metadata);
   uint32_t metadata_count=FN(f1,0x1006fca0)(metadata);
   if(!metadata_size||metadata_size>4000000||!metadata_count)return 104;
   uint8_t *encoded=private_guarded_calloc(1,metadata_size);if(!encoded)return 105;
   if(FN(f5,0x100bc434)(metadata,(uintptr_t)encoded,metadata_size,0,0))return 106;
   if(lowres)snprintf(path,sizeof(path),"%s/lowres-metadata.kurre",argv[5]);else snprintf(path,sizeof(path),"%s/frame%u-output%u-metadata.kurre",argv[5],n,i);
   f=fopen(path,"wbx");if(!f||fwrite(encoded,metadata_size,1,f)!=1||fclose(f))return 107;
   printf("ORIGINAL_WHOLE_HDR_METADATA bytes=%u stashes=%u fnv=%08x\n",metadata_size,metadata_count,fnv(encoded,metadata_size));
   private_guarded_free(encoded);
   written_outputs++;
   if(FN(f3,0x100b9390)(engine,(uintptr_t)task,i))return 84;
  }
 }
 int complete=task[8]!=0;printf("ORIGINAL_WHOLE_HDR_TASK_COMPLETE value=%d written_outputs=%u\n",complete,written_outputs);
 uint32_t ended=FN(framework_f2,0x100b972c)(engine,(uintptr_t)task);printf("ORIGINAL_WHOLE_HDR_END status=%08x\n",ended);
 FN(f1,0x100a55dc)((uintptr_t)&engine);if(engine)return 85;
 for(unsigned n=0;n<ORIGINAL_PRIVATE_FRAME_COUNT;n++){private_guarded_free(raw[n]);FN(f1,0x100bb7f0)((uintptr_t)&pools[n]);if(pools[n])return 86;}
 FN(f1,0x100bfcb0)((uintptr_t)&tuning);free(dcc);free(nvm);if(tuning)return 87;
 if(factory)FN(f1,0x100bb7f0)((uintptr_t)&factory);free(factory_data);if(private_live_bytes)fprintf(stderr,"PRIVATE_LIVE_BYTES_AT_EXIT %u\n",(unsigned)private_live_bytes);
#ifdef ORIGINAL_PRIVATE_GPU
 /* GPU pipes: Icaros keeps one small device-scope object until process exit. */
 if(factory||private_live_bytes>4096)return 99;
#else
 if(factory||private_live_bytes)return 99;
#endif
 for(unsigned i=0;i<win_used;i++)if(!win_objects[i].closed)return 92;
 for(unsigned i=0;i<128;i++)if(win_criticals[i].key)return 93;
#if ORIGINAL_PRIVATE_DNG_OUTPUT
 printf("PRIVATE_DNG_PACKED_RATIONAL_STORES count=%d bounds_checked=true original_code_unchanged=true\n",private_dng_alignment_stores);
#endif
 printf("ORIGINAL_WHOLE_HDR_RELEASE heap0=true hardware=false full_pixel_parity=false\n");return status?88:(ended?89:(!complete||!written_outputs?91:0));
}
