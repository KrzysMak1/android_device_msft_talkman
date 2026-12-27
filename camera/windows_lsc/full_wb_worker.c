/* Full original AWB consumers. Keep native_lsc_worker.c unchanged because
 * AF and AWB executables embed that established image/math runtime. */
#define main talkman_lsc_legacy_entry
#include "native_lsc_worker.c"
#undef main
#include "front_colour_diag.h"
#include <android/log.h>
#include "original_color_math.h"
#include "../talkman_camsched.h"
static int calculate_full_lsc(const struct lsc_request *request,struct lsc_reply *reply,
 uint64_t temporal_stream,uint32_t awb_result_mode) {
 const int temporal=request->magic==LSC_TEMPORAL_MAGIC||request->magic==LSC_TEMPORAL_META_MAGIC;
 if(temporal&&!temporal_stream)return 1;
 int direct_lux=temporal||request->magic==LSC_ORIGINAL_CCT_LUX_MAGIC||request->magic==LSC_ORIGINAL_CCT_LUX_META_MAGIC;
 int direct=direct_lux||request->magic==LSC_ORIGINAL_CCT_MAGIC||request->magic==LSC_ORIGINAL_CCT_META_MAGIC;
 if((!direct&&request->magic!=LSC_MAGIC&&request->magic!=LSC_META_MAGIC)||request->gain_q8<256||request->gain_q8>65535)return 1;
 int16_t cct=-1;
 float lux=-1.0f;
 if(direct){
  if(request->red_q8<1000||request->red_q8>20000)return 2;
  if(direct_lux){
   memcpy(&lux,&request->blue_q8,sizeof(lux));
   if(!isfinite(lux)||lux<0.0f)return 2;
  } else if(request->blue_q8)return 2;
  cct=(int16_t)request->red_q8;
 } else {
  if(request->red_q8<32||request->red_q8>512||request->blue_q8<32||request->blue_q8>512)return 1;
  int16_t response[2]={(int16_t)request->red_q8,(int16_t)request->blue_q8};uint32_t projection[5]={0xffff,0,0,0,0};
  FN(f3,0x4a785c)((uintptr_t)response,(uintptr_t)projection,awb+0x3a4);
  const uint32_t *lut=*(const uint32_t **)(awb+0x2e0);
  if(FN(f10,0x4a8048)((uintptr_t)lut,28,256,response[0],256,response[1],~0u,~0u,(uintptr_t)&cct,0))return 2;
  if(cct<1000||cct>20000)return 3;
 }
 /* Real NIPS scene illuminance (LuxLevelFloat from AWB+0x48) activates the
  * priority-1 DCC 0006/03 lux table in 0x4d5420; -1.0f keeps gain fallback. */
 const int metadata=request->magic==LSC_META_MAGIC||request->magic==LSC_ORIGINAL_CCT_META_MAGIC||
     request->magic==LSC_ORIGINAL_CCT_LUX_META_MAGIC||request->magic==LSC_TEMPORAL_META_MAGIC;
 const uintptr_t selected=metadata?metadata_core:core;
 static uint64_t history_stream[2];
 if(temporal&&history_stream[metadata]!=temporal_stream){
  *(uint8_t *)(selected+0xac)=0;  /* previous result validity */
  *(uint8_t *)(selected+0x134)=0; /* illuminant selection state */
  *(uint32_t *)(selected+0x138)=0;
 }
 history_stream[metadata]=0;
 /* 0x49f978 supplies -1 for each auxiliary score when neither upstream
  * illuminant analysis is available. NOT 1:1 with Windows. The legacy
  * wire field uses AWB+0x40 as a stage proxy. lscsched supplies stage 0
  * for paired automatic updates (0x459132, 0x4d5760). */
 const int32_t absent=temporal?-1:0;
 if(FN(lsc_frame_fn,0x4d5420)(selected,lux,(uint32_t)cct,request->gain_q8,absent,absent,
                   (uintptr_t)empty_analysis,0,temporal,awb_result_mode,0))return 4;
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
 history_stream[metadata]=temporal_stream;
 reply->cct=(uint32_t)cct;reply->strength=*(const float *)(r+0x18);
 return 0;
}

#ifndef TALKMAN_LSC_EMBEDDED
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
 if(calculate_full_lsc(&selftest,&proof,0,0)||proof.cct!=(front_mode?3945u:3695u)){fprintf(stderr,"Stock response/CCT self-test failed\n");return 66;}
 if(geteuid()==0&&(setgroups(0,NULL)||setgid(1006)||setuid(1006)))return 70;
 int server=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);if(server<0)return 67;
 struct sockaddr_un address={.sun_family=AF_UNIX};
 if(strlen(socket_path)>=sizeof(address.sun_path))return 68;
 strcpy(address.sun_path,socket_path);umask(0007);unlink(socket_path);
 if(bind(server,(struct sockaddr *)&address,sizeof(address))||listen(server,2))return 69;
 printf("STOCK_LSC_READY sensor=%u realOwnerNVM reference=%ux%u logicalMesh=17x13 WindowsCCT=%u gainFallback; socket=%s\n",front_mode,front_mode?2600:5344,front_mode?1952:3744,proof.cct,socket_path);
 /* NOT 1:1 with Windows: raise only the per-frame 3A thread after loader/selftest. */
 const char *sched_name=front_mode?"talkman-stock-lscd-front":"talkman-stock-lscd-rear";
 struct talkman_camsched_state camsched=TALKMAN_CAMSCHED_STATE_INIT;
 (void)talkman_camsched_apply(&camsched,TALKMAN_CAMSCHED_ROLE_3A,"TalkmanWindowsLSC",sched_name);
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
    else (void)talkman_camsched_sync(&camsched,TALKMAN_CAMSCHED_ROLE_3A,"TalkmanWindowsLSC",sched_name);
   }
  }
  for(unsigned i=1;i<9;++i)if(peers[i].fd>=0&&peers[i].revents) {
   union {struct lsc_request legacy;struct lsc_temporal_request temporal;struct color_original_request full;} input;
   ssize_t bytes=(peers[i].revents&POLLIN)?recv(peers[i].fd,&input,sizeof(input),MSG_TRUNC):-1;
   if(bytes==sizeof(input.full)&&(input.full.magic==COLOR_SRGB_VIEW_MAGIC||input.full.magic==COLOR_SRGB_STILL_MAGIC)){
    struct color_srgb_reply reply={.plain={.magic=input.full.magic,.sequence=input.full.sequence}};
    input.full.magic=input.full.magic==COLOR_SRGB_STILL_MAGIC?COLOR_ORIGINAL_STILL_MAGIC:COLOR_ORIGINAL_VIEW_MAGIC;
    reply.plain.status=calculate_original_color(&input.full,&reply.plain,reply.full);
    if(send(peers[i].fd,&reply,sizeof(reply),MSG_NOSIGNAL)!=sizeof(reply)){close(peers[i].fd);peers[i].fd=-1;}continue;
   }
   if(bytes==sizeof(input.full)&&(input.full.magic==COLOR_ORIGINAL_VIEW_MAGIC||input.full.magic==COLOR_ORIGINAL_STILL_MAGIC)){
    struct color_reply reply={.magic=input.full.magic,.sequence=input.full.sequence};reply.status=calculate_original_color(&input.full,&reply,NULL);
    if(send(peers[i].fd,&reply,sizeof(reply),MSG_NOSIGNAL)!=sizeof(reply)){close(peers[i].fd);peers[i].fd=-1;}continue;
   }
   if(bytes==sizeof(input.temporal)&&(input.temporal.base.magic==LSC_TEMPORAL_MAGIC||
      input.temporal.base.magic==LSC_TEMPORAL_META_MAGIC)){
    const struct lsc_temporal_request *request=&input.temporal;
    struct lsc_reply reply={.magic=request->base.magic,.sequence=request->base.sequence};
    reply.status=calculate_full_lsc(&request->base,&reply,request->stream,request->awb_result_mode);
    if(send(peers[i].fd,&reply,sizeof(reply),MSG_NOSIGNAL)!=sizeof(reply)){close(peers[i].fd);peers[i].fd=-1;}
    continue;
   }
   if(bytes!=sizeof(input.legacy)){close(peers[i].fd);peers[i].fd=-1;continue;}
   struct lsc_request request=input.legacy;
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
    struct lsc_reply reply={.magic=request.magic,.sequence=request.sequence};
    reply.status=(uint32_t)calculate_full_lsc(&request,&reply,0,0);
    if(send(peers[i].fd,&reply,sizeof(reply),MSG_NOSIGNAL)!=sizeof(reply)){close(peers[i].fd);peers[i].fd=-1;}
   }
  }
 }
 close(server);unlink(socket_path);return 0;
}

#endif
