/* Original Windows IQ math rehosting experiment. No driver/device entry points.
 * Unsupported imports abort; run only in the isolated validation executable.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <sys/mman.h>
#include <unistd.h>
#include "win_image.h"

static uint32_t allocations, frees;
static void unsupported(const char *name) {
    fprintf(stderr,"UNSUPPORTED ORIGINAL IMPORT: %s\n",name);abort();
}
static void *pool_alloc(uint32_t type, uint32_t n, uint32_t tag) {
    (void)type;(void)tag;
    if (!n || n>32*1024*1024) abort();
    uint32_t *p=calloc(1,n+16);if(!p)abort();
    p[0]=0x4c495149;p[1]=n;allocations++;return p+4;
}
static void pool_free(void *p) {
    if(!p)return;
    uint32_t *base=(uint32_t *)p-4;
    if(base[0]!=0x4c495149)abort();
    base[0]=0;frees++;free(base);
}
static void pool_free_tag(void *p,uint32_t tag) {(void)tag;pool_free(p);}
static int bounded_copy(void *dst,size_t cap,const void *src,size_t n) {
    if(n>cap)abort();memcpy(dst,src,n);return 0;
}
static int copy_string(char *dst,size_t cap,const char *src) {
    size_t n=strlen(src);if(n>=cap)abort();memcpy(dst,src,n+1);return 0;
}
static int copy_string_n(char *dst,size_t cap,const char *src,size_t count) {
    size_t n=strnlen(src,count);if(n>=cap)abort();memcpy(dst,src,n);dst[n]=0;return 0;
}
static int format_string(char *dst,size_t cap,const char *fmt,void *args) {
    va_list ap;
    _Static_assert(sizeof(ap)==sizeof(args),"ARM32 varargs pointer ABI required");
    memcpy(&ap,&args,sizeof(ap));int n=vsnprintf(dst,cap,fmt,ap);
    if(n<0 || (size_t)n>=cap)abort();return n;
}
#include "win_imports.h"
static uint32_t fnv(const void *p,size_t n) {
    uint32_t h=2166136261u;const uint8_t *b=p;
    for(size_t i=0;i<n;++i)h=(h^b[i])*16777619u;
    return h;
}
static void *read_file(const char *path,size_t expected) {
    FILE *f=fopen(path,"rb");if(!f)return NULL;
    void *p=malloc(expected);if(!p){fclose(f);return NULL;}
    size_t n=fread(p,1,expected,f);int trailing=fgetc(f);fclose(f);
    if(n!=expected || trailing!=EOF){free(p);return NULL;}return p;
}
static void *load_image(const char *path) {
    void *raw=read_file(path,WIN_IMAGE_SIZE);
    if(!raw || fnv(raw,WIN_IMAGE_SIZE)!=WIN_IMAGE_FNV){free(raw);return NULL;}
    /* No MAP_FIXED: never replace an existing mapping. Old kernels may ignore
     * NOREPLACE, so also verify the returned address before using it. */
    void *p=mmap((void *)WIN_BASE,WIN_IMAGE_SIZE,PROT_READ|PROT_WRITE,
                 MAP_PRIVATE|MAP_ANONYMOUS|0x100000,-1,0);
    if(p==MAP_FAILED){free(raw);return NULL;}
    if((uintptr_t)p!=WIN_BASE){munmap(p,WIN_IMAGE_SIZE);free(raw);return NULL;}
    memcpy(p,raw,WIN_IMAGE_SIZE);free(raw);
    for(size_t i=0;i<sizeof(imports)/sizeof(imports[0]);++i)
        *(uintptr_t *)(WIN_BASE+imports[i].rva)=(uintptr_t)imports[i].target;
    /* Original memcpy dispatcher: choose its portable integer implementation.
     * The auto detector reads Windows' KUSER_SHARED_DATA CPU feature page,
     * which does not exist on Linux. No image-algorithm instructions change. */
    *(uint8_t *)0x600008=2;
    if(mprotect(p,WIN_IMAGE_SIZE,PROT_READ))abort();
    for(size_t i=0;i<sizeof(sections)/sizeof(sections[0]);++i){
        const struct section *s=&sections[i];
        int prot=PROT_READ;
        if(s->flags&0x80000000u)prot|=PROT_WRITE;
        if(s->flags&0x20000000u)prot|=PROT_EXEC;
        if((prot&PROT_WRITE)&&(prot&PROT_EXEC))abort();
        if(mprotect((uint8_t *)p+s->rva,(s->size+4095)&~4095u,prot))abort();
    }
    __builtin___clear_cache(p,(char *)p+WIN_IMAGE_SIZE);
    return p;
}
typedef uintptr_t (*f0)(void);
typedef uintptr_t (*f1)(uintptr_t);
typedef uintptr_t (*f3)(uintptr_t,uintptr_t,uintptr_t);
typedef uintptr_t (*f4)(uintptr_t,uintptr_t,uintptr_t,uintptr_t);
typedef uintptr_t (*f5)(uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
typedef uintptr_t (*f6)(uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
typedef uintptr_t (*f10)(uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
#define FN(t,a) ((t)((uintptr_t)(a)|1u))
static uintptr_t get_block(uintptr_t parser,uint32_t id) {
    uintptr_t out=0,dict=*(uint32_t *)(parser+0x10);
    if(FN(f3,0x446b4c)(dict,id,(uintptr_t)&out))return 0;return out;
}
/* Real stock math in a separate process. A math failure never kills camera HAL. */
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <math.h>
#include <grp.h>
#include <poll.h>
#include "lsc_protocol.h"
#include "front_owner_identity.h"
#include "talkman_nvm_check.h"
typedef uintptr_t (*lsc_f8)(uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
typedef int (__attribute__((pcs("aapcs-vfp"))) *lsc_frame_fn)(
 uintptr_t,float,uint32_t,uint32_t,int32_t,int32_t,uintptr_t,
 uint32_t,uint32_t,uint32_t,uint32_t);
static uintptr_t core,metadata_core,awb,tuning_iq,color_core;
static int front_mode;
static uint32_t empty_analysis[64];
static int initialize_math(const char *image_path,const char *dcc_path,const char *nvm_path) {
 if(!load_image(image_path))return 1;
 /* The DCC is the stock Windows tuning file (same for every unit): keep its
  * integrity hash.  The NVM is this phone's own factory calibration: accept
  * any structurally valid image instead of one unit's exact bytes. */
 size_t dcc_size=front_mode?FRONT_DCC_SIZE:DCC_SIZE,nvm_size=0;
 void *dcc=read_file(dcc_path,dcc_size);
 struct talkman_nvm_info nvm_info;int nvm_why=0;
 void *nvm=talkman_nvm_load(nvm_path,front_mode,&nvm_size,&nvm_info,&nvm_why);
 if(!dcc||fnv(dcc,dcc_size)!=(front_mode?FRONT_DCC_FNV:DCC_FNV))return 2;
 if(!nvm){fprintf(stderr,"TALKMAN_NVM rejected path=%s front=%d reason=%d\n",nvm_path,front_mode,nvm_why);return 2;}
 fprintf(stderr,"TALKMAN_NVM accepted front=%d size=%u records=%u fnv=%08x (informational)\n",front_mode,nvm_info.size,nvm_info.directory_records,nvm_info.fnv);
 uintptr_t wrapper=FN(f0,0x456c88)();if(!wrapper)return 3;
 uintptr_t parser=*(uint32_t *)(wrapper+4);
 if(FN(f4,0x49b348)(parser,(uintptr_t)dcc,dcc_size,0))return 4;
 uintptr_t iq=get_block(parser,6),af=get_block(parser,0x21);
 tuning_iq=iq;
 uintptr_t tuning=FN(f4,0x49cc30)(iq,(uintptr_t)nvm,0,0);if(!tuning)return 5;
 unsigned width=front_mode?2600:5344,height=front_mode?1952:3744;
 if(*(uint16_t *)(tuning+0x70)!=width||*(uint16_t *)(tuning+0x72)!=height)return 6;
 core=FN(lsc_f8,0x4d4d94)(tuning+4,0,0,17,13,width,height,tuning+0x54);if(!core)return 7;
 /* Android's public map spans the full RAW active array. Use the original
  * Windows crop initializer for the front module's four-pixel border;
  * neither a wide preview crop nor a binned mode may change this domain.
  * A separate original core preserves each generator's temporal state.
  */
 metadata_core=FN(lsc_f8,0x4d4d94)(tuning+4,front_mode?2592:0,front_mode?1944:0,17,13,width,height,tuning+0x54);if(!metadata_core)return 10;
 uintptr_t color=FN(f5,0x482848)(iq,af,(uintptr_t)nvm,0,0);if(!color)return 8;
 color_core=FN(f3,0x48f844)(color+4,0,0);if(!color_core)return 11;
 uint32_t cfg[16]={0};((uint16_t *)cfg)[6]=1;((uint16_t *)cfg)[7]=1;
 awb=FN(f6,0x497048)(color+0x9c,color+0x2f4,color+0x30c,color+0x4f8,color+0x500,(uintptr_t)cfg);
 if(!awb||*(uint8_t *)(awb+0x3a4)!=28)return 9;
 return 0;
}
static int calculate_color(const struct color_request *request,struct color_reply *reply) {
 _Static_assert(sizeof(struct color_request)==sizeof(struct lsc_request),"color transport ABI");
 unsigned red=request->response_q8&65535u,blue=request->response_q8>>16;
 if((request->magic!=COLOR_VIEW_MAGIC&&request->magic!=COLOR_STILL_MAGIC)||
    red<32||red>512||blue<32||blue>512||request->analog_q8<256||request->analog_q8>65535||
    request->digital_q8<256||request->digital_q8>65535)return 1;
 int16_t response[2]={(int16_t)red,(int16_t)blue},cct=-1,gains[3]={0};
 uint32_t projection[5]={0xffff,0,0,0,0};
 FN(f3,0x4a785c)((uintptr_t)response,(uintptr_t)projection,awb+0x3a4);
 if((int8_t)projection[0]<0||(int8_t)projection[0]>=28||
    (int8_t)(projection[0]>>8)<0||(int8_t)(projection[0]>>8)>=28)return 2;
 const uint32_t *lut=*(const uint32_t **)(awb+0x2e0);
 if(FN(f10,0x4a8048)((uintptr_t)lut,28,256,response[0],256,response[1],~0u,~0u,(uintptr_t)&cct,0)||cct<1000||cct>20000)return 3;
 FN(f6,0x4ba768)(response[0],response[1],0,(uintptr_t)&gains[0],(uintptr_t)&gains[1],(uintptr_t)&gains[2]);
 uint32_t wb[32];memcpy(wb,(const void *)(awb+0x1c),sizeof(wb));
 wb[1]=(uint32_t)cct;wb[2]=wb[4]=(uint32_t)response[0];wb[3]=wb[5]=(uint32_t)response[1];
 for(unsigned i=0;i<6;++i)wb[6+i]=(uint32_t)gains[i%3];
 memcpy((uint8_t *)wb+0x48,projection,sizeof(projection));
 /* Proven original caller layout: flash-used byte, sensor DG, sensor AG.
  * Word1 of mode selects STILL only for values2/4, otherwise VIDEO/VF.
  * Unknown physical illuminance stays at the original -1 default.
  */
 uint32_t ae[8]={0,request->digital_q8,request->analog_q8,0,0,0,0,0};
 uint32_t mode[8]={0,request->magic==COLOR_STILL_MAGIC?2u:0u,0,0,0,0,0,0};
 FN(f5,0x48fef8)(color_core,(uintptr_t)ae,0,(uintptr_t)wb,(uintptr_t)mode);
 uintptr_t result=FN(f1,0x490204)(color_core);
 if(!result)return 4;
 memcpy(reply->matrix,(const void *)(result+44),sizeof(reply->matrix));
 reply->desaturation=*(const uint32_t *)(color_core+0x2b8);
 for(unsigned r=0;r<3;++r){int64_t sum=0;for(unsigned c=0;c<3;++c){int32_t v=reply->matrix[r*3+c];if(v<-131072||v>131072)return 5;sum+=v;}if(sum<16000||sum>16800)return 6;}
 return 0;
}
static int calculate(const struct lsc_request *request,struct lsc_reply *reply) {
 if((request->magic!=LSC_MAGIC&&request->magic!=LSC_META_MAGIC)||request->red_q8<32||request->red_q8>512||
    request->blue_q8<32||request->blue_q8>512||request->gain_q8<256||request->gain_q8>65535)return 1;
 int16_t response[2]={(int16_t)request->red_q8,(int16_t)request->blue_q8},cct=-1;
 uint32_t projection[5]={0xffff,0,0,0,0};
 FN(f3,0x4a785c)((uintptr_t)response,(uintptr_t)projection,awb+0x3a4);
 const uint32_t *lut=*(const uint32_t **)(awb+0x2e0);
 if(FN(f10,0x4a8048)((uintptr_t)lut,28,256,response[0],256,response[1],~0u,~0u,(uintptr_t)&cct,0))return 2;
 if(cct<1000||cct>20000)return 3;
 /* Native Qualcomm lux_idx is NOT illuminance in lux. Use the original,
  * explicitly supported gain-based fallback, never mislabel lux_idx as lux.
  */
 uintptr_t selected=request->magic==LSC_META_MAGIC?metadata_core:core;
 if(FN(lsc_frame_fn,0x4d5420)(selected,-1.0f,(uint32_t)cct,request->gain_q8,0,0,
                   (uintptr_t)empty_analysis,0,0,0,0))return 4;
 const uint8_t *r=(const uint8_t *)(selected+0x5c);
 if(!r[0x14]||*(uint32_t *)(r+0xc)!=17||*(uint32_t *)(r+0x10)!=13)return 5;
 const unsigned offsets[]={0x2c,0x30,0x34,0x38}; /* R,Gr,B,Gb */
 for(unsigned c=0;c<4;++c) {
  const float *p=*(const float **)(r+offsets[c]);
  for(unsigned i=0;i<221;++i) {
   if(!isfinite(p[i])||p[i]<.99f||p[i]>=8.0f)return 6;
   reply->gains[c*221+i]=p[i];
  }
 }
 reply->cct=(uint32_t)cct;reply->strength=*(const float *)(r+0x18);
 return 0;
}
static int calculate_linear(const struct linear_request *request,struct linear_reply *reply) {
 _Static_assert(sizeof(struct linear_curve)==72,"original Windows curve ABI");
 _Static_assert(sizeof(struct linear_request)==sizeof(struct lsc_request),"request transport ABI");
 if(request->magic!=LINEAR_MAGIC||request->analog_q8<256||request->analog_q8>65535||
    request->digital_q8<256||request->digital_q8>65535||request->reserved)return 1;
 /* Original Windows ConfigureLinearization478ebc physical channel order.
  * Its AG/DG lookup44a4fc reverses the first two output arguments.
  */
 if(FN(lsc_f8,0x44a4fc)(0,request->analog_q8,request->digital_q8,tuning_iq,
      (uintptr_t)&reply->black[1],(uintptr_t)&reply->black[0],
      (uintptr_t)&reply->black[2],(uintptr_t)&reply->black[3]))return 2;
 const unsigned whites[]={0x280,0x27e,0x284,0x282}; /* R,Gr,Gb,B */
 for(unsigned c=0;c<4;++c) {
  struct linear_curve *p=reply->curves+c;uint16_t white=*(uint16_t *)(tuning_iq+whites[c]);
  if(white!=1023||reply->black[c]>=white)return 3;
  if(FN(lsc_f8,0x44a838)(0,tuning_iq,white,reply->black[c],
          (uintptr_t)p->base,(uintptr_t)p->delta,(uintptr_t)p->knees,0))return 4;
  for(unsigned i=0;i<9;++i)if(p->base[i]>4095||!isfinite(p->delta[i])||p->delta[i]<0||p->delta[i]>=512)return 5;
  for(unsigned i=0;i<8;++i)if(p->knees[i]>4095||(i&&p->knees[i]<p->knees[i-1]))return 6;
 }
 return 0;
}
int main(int argc,char **argv) {
 setvbuf(stdout,NULL,_IONBF,0);
 const char *image="/vendor/etc/camera/windows-iq-mapped.bin";
 const char *dcc="/vendor/etc/camera/windows-rear.dcc";
 const char *nvm="/data/vendor/camera/windows-owner-parsed-nvm.bin";
 const char *socket_path=LSC_SOCKET;
 front_mode=argc>=2&&!strcmp(argv[1],"front");
 if(front_mode){dcc="/vendor/etc/camera/windows-front.dcc";nvm="/data/vendor/camera/windows-owner-front-parsed-nvm.bin";socket_path=LSC_FRONT_SOCKET;}
 if(front_mode&&argc==6){image=argv[2];dcc=argv[3];nvm=argv[4];socket_path=argv[5];}
 else if(front_mode&&argc!=2)return 64;
 else if(argc==5){image=argv[1];dcc=argv[2];nvm=argv[3];socket_path=argv[4];}
 else if(!front_mode&&argc!=1)return 64;
 int status=initialize_math(image,dcc,nvm);
 if(status){fprintf(stderr,"Stock LSC initialization failed=%d\n",status);return 65;}
 struct lsc_request selftest={LSC_MAGIC,0,front_mode?158:171,front_mode?114:130,256};
 struct lsc_reply proof={0};
 if(calculate(&selftest,&proof)||proof.cct!=(front_mode?3945u:3695u)){fprintf(stderr,"Stock response/CCT self-test failed\n");return 66;}
 if(geteuid()==0&&(setgroups(0,NULL)||setgid(1006)||setuid(1006)))return 70;
 int server=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);if(server<0)return 67;
 struct sockaddr_un address={.sun_family=AF_UNIX};
 if(strlen(socket_path)>=sizeof(address.sun_path))return 68;
 strcpy(address.sun_path,socket_path);umask(0007);unlink(socket_path);
 if(bind(server,(struct sockaddr *)&address,sizeof(address))||listen(server,2))return 69;
 printf("STOCK_LSC_READY sensor=%u realOwnerNVM reference=%ux%u logicalMesh=17x13 WindowsCCT=%u gainFallback; socket=%s\n",front_mode,front_mode?2600:5344,front_mode?1952:3744,proof.cct,socket_path);
 struct pollfd peers[9];memset(peers,0,sizeof(peers));
 peers[0]=(struct pollfd){server,POLLIN,0};
 for(unsigned i=1;i<9;++i)peers[i].fd=-1;
 for(;;) {
  int ready=poll(peers,9,-1);if(ready<0){if(errno==EINTR)continue;break;}
  if(peers[0].revents&POLLIN) {
   int client=accept4(server,NULL,NULL,SOCK_CLOEXEC);
   if(client>=0) {
    struct ucred peer;socklen_t length=sizeof(peer);int placed=0;
    if(!getsockopt(client,SOL_SOCKET,SO_PEERCRED,&peer,&length)&&(peer.uid==0||peer.uid==1006))
     for(unsigned i=1;i<9;++i)if(peers[i].fd<0){peers[i]=(struct pollfd){client,POLLIN,0};placed=1;break;}
    if(!placed)close(client);
   }
  }
  for(unsigned i=1;i<9;++i)if(peers[i].fd>=0&&peers[i].revents) {
   struct lsc_request request;
   if(!(peers[i].revents&POLLIN)||recv(peers[i].fd,&request,sizeof(request),0)!=sizeof(request)) {
    close(peers[i].fd);peers[i].fd=-1;continue;
   }
   if(request.magic==COLOR_VIEW_MAGIC||request.magic==COLOR_STILL_MAGIC) {
    struct color_request color;memcpy(&color,&request,sizeof(color));
    struct color_reply reply={.magic=request.magic,.sequence=request.sequence};
    reply.status=(uint32_t)calculate_color(&color,&reply);
    if(send(peers[i].fd,&reply,sizeof(reply),MSG_NOSIGNAL)!=sizeof(reply)){close(peers[i].fd);peers[i].fd=-1;}
   } else if(request.magic==LINEAR_MAGIC) {
    struct linear_request linear;memcpy(&linear,&request,sizeof(linear));
    struct linear_reply reply={.magic=LINEAR_MAGIC,.sequence=request.sequence};
    reply.status=(uint32_t)calculate_linear(&linear,&reply);
    if(send(peers[i].fd,&reply,sizeof(reply),MSG_NOSIGNAL)!=sizeof(reply)){close(peers[i].fd);peers[i].fd=-1;}
   } else {
    struct lsc_reply reply={.magic=request.magic==LSC_META_MAGIC?LSC_META_MAGIC:LSC_MAGIC,.sequence=request.sequence};
    reply.status=(uint32_t)calculate(&request,&reply);
    if(send(peers[i].fd,&reply,sizeof(reply),MSG_NOSIGNAL)!=sizeof(reply)){close(peers[i].fd);peers[i].fd=-1;}
   }
  }
 }
 close(server);unlink(socket_path);return 0;
}
