#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include "lsc_client.h"
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
/* A v21 worker closes the extended request. Its backoff must not affect
 * the legacy color, linearization or LSC connection. */
static int descriptors[6]={-1,-1,-1,-1,-1,-1};
static time_t retries[6];
static uint32_t sequence;
static int connect_worker(unsigned sensor) {
 int descriptor=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);
 if(descriptor<0)return -1;
 struct timeval timeout={0,50000};
 if(setsockopt(descriptor,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout))||
    setsockopt(descriptor,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout)))goto failed;
 struct sockaddr_un address={.sun_family=AF_UNIX};strcpy(address.sun_path,sensor?LSC_FRONT_SOCKET:LSC_SOCKET);
 if(connect(descriptor,(struct sockaddr *)&address,sizeof(address)))goto failed;
 struct ucred peer;socklen_t size=sizeof(peer);
 if(getsockopt(descriptor,SOL_SOCKET,SO_PEERCRED,&peer,&size)||peer.uid!=1006)goto failed;
 return descriptor;
failed:
 close(descriptor);return -1;
}
static int exchange_size(unsigned sensor,const void *input,size_t input_bytes,uint32_t magic,void *output,size_t bytes) {
 const int temporal=magic==LSC_TEMPORAL_MAGIC||magic==LSC_TEMPORAL_META_MAGIC;
 if(sensor>1||!input||!output||(input_bytes!=20&&input_bytes!=128&&
    !(temporal&&input_bytes==sizeof(struct lsc_temporal_request))))return -1;
 pthread_mutex_lock(&lock);
 const unsigned slot=sensor+(temporal?4u:(magic==COLOR_SRGB_VIEW_MAGIC||magic==COLOR_SRGB_STILL_MAGIC)?2u:0u);
 int descriptor=descriptors[slot];time_t retry_after=retries[slot];struct timespec now;clock_gettime(CLOCK_MONOTONIC,&now);
 int status=-1;
 int cached=descriptor>=0;
 if(!cached&&now.tv_sec<retry_after)goto done;
 for(unsigned attempt=0;attempt<2;++attempt) {
  if(descriptor<0){descriptor=connect_worker(sensor);if(descriptor<0)goto failed;}
  uint32_t request[128/4];memcpy(request,input,input_bytes);request[0]=magic;request[1]=++sequence;
  const ssize_t sent=send(descriptor,request,input_bytes,MSG_NOSIGNAL);
  if(sent!=(ssize_t)input_bytes||
     recv(descriptor,output,bytes,MSG_TRUNC)!=(ssize_t)bytes) {
   /* An init-managed worker can restart while this process retains its
    * socket. Retry that stale connection once immediately, without the
    * normal absent-worker backoff or a multi-second calibration gap.
    * Temporal history may advance before a reply is lost: retry its
    * unqueued (negative send) request only, not ambiguous delivery.
    */
   if(cached&&!attempt&&(!temporal||sent<0)){close(descriptor);descriptor=-1;continue;}
   goto failed;
  }
  uint32_t *header=output;
  if(header[0]!=magic||header[1]!=sequence)goto failed;
  if(header[2]){
   /* A complete original-color input rejection is not a broken socket.
    * Keep the existing response fallback eligible; never accept this result. */
   if((magic==COLOR_ORIGINAL_VIEW_MAGIC||magic==COLOR_ORIGINAL_STILL_MAGIC)&&
      header[2]>=3&&header[2]<=7){retry_after=0;goto done;}
   goto failed;
  }
  status=0;retry_after=0;goto done;
 }
failed:
 if(descriptor>=0)close(descriptor);
 descriptor=-1;retry_after=now.tv_sec+5;
done:
 descriptors[slot]=descriptor;retries[slot]=retry_after;
 pthread_mutex_unlock(&lock);return status;
}
static int exchange(unsigned sensor,const void *input,uint32_t magic,void *output,size_t bytes){return exchange_size(sensor,input,20,magic,output,bytes);}
static int validate_lsc(const struct lsc_reply *output) {
 if(output->cct<1000||output->cct>20000)return -1;
 for(unsigned i=0;i<4*221;++i)
  if(!isfinite(output->gains[i])||output->gains[i]<.99f||output->gains[i]>=8.0f)return -1;
 return 0;
}
static int query_lsc(unsigned sensor,const struct lsc_request *input,struct lsc_reply *output,uint32_t magic) {
 if(exchange(sensor,input,magic,output,sizeof(*output)))return -1;
 return validate_lsc(output);
}
int talkman_lsc_temporal_query(unsigned sensor,const struct lsc_temporal_request *input,
 struct lsc_reply *output,int metadata){
 const uint32_t magic=metadata?LSC_TEMPORAL_META_MAGIC:LSC_TEMPORAL_MAGIC;
 if(exchange_size(sensor,input,sizeof(*input),magic,output,sizeof(*output)))return -1;
 return validate_lsc(output);
}
static uint32_t lsc_wire_magic(const struct lsc_request *input,int meta) {
 if(!input)return meta?LSC_META_MAGIC:LSC_MAGIC;
 if(input->magic==LSC_ORIGINAL_CCT_LUX_MAGIC||input->magic==LSC_ORIGINAL_CCT_LUX_META_MAGIC)
  return meta?LSC_ORIGINAL_CCT_LUX_META_MAGIC:LSC_ORIGINAL_CCT_LUX_MAGIC;
 if(input->magic==LSC_ORIGINAL_CCT_MAGIC||input->magic==LSC_ORIGINAL_CCT_META_MAGIC)
  return meta?LSC_ORIGINAL_CCT_META_MAGIC:LSC_ORIGINAL_CCT_MAGIC;
 return meta?LSC_META_MAGIC:LSC_MAGIC;
}
int talkman_lsc_query_sensor(unsigned sensor,const struct lsc_request *input,struct lsc_reply *output){return query_lsc(sensor,input,output,lsc_wire_magic(input,0));}
int talkman_lsc_metadata_query(unsigned sensor,const struct lsc_request *input,struct lsc_reply *output){return query_lsc(sensor,input,output,lsc_wire_magic(input,1));}
int talkman_lsc_query(const struct lsc_request *input,struct lsc_reply *output){return talkman_lsc_query_sensor(0,input,output);}
__attribute__((visibility("default")))
int talkman_color_query(unsigned sensor,const struct color_request *input,struct color_reply *output){
 if(!input||(input->magic!=COLOR_VIEW_MAGIC&&input->magic!=COLOR_STILL_MAGIC)||exchange(sensor,input,input->magic,output,sizeof(*output)))return -1;
 for(unsigned r=0;r<3;++r){int64_t sum=0;for(unsigned c=0;c<3;++c){int32_t v=output->matrix[r*3+c];if(v<-131072||v>131072)return -1;sum+=v;}if(sum<16000||sum>16800)return -1;}
 return 0;
}
int talkman_linear_query(unsigned sensor,const struct linear_request *input,struct linear_reply *output){
 if(sensor>1||!input||!output||input->analog_q8<256||input->analog_q8>65535||
    input->digital_q8<256||input->digital_q8>65535||input->reserved)return -1;
 if(exchange(sensor,input,LINEAR_MAGIC,output,sizeof(*output)))return -1;
 for(unsigned c=0;c<4;++c){
  const struct linear_curve *p=output->curves+c;
  if(output->black[c]>=1023||p->padding)return -1;
  for(unsigned i=0;i<9;++i)if(p->base[i]>4095||!isfinite(p->delta[i])||p->delta[i]<0||p->delta[i]>=512)return -1;
  for(unsigned i=0;i<8;++i)if(p->knees[i]>4095||(i&&p->knees[i]<p->knees[i-1]))return -1;
 }
 return 0;
}

static int validate_original_matrix(const struct color_reply *output)
{
 for(unsigned r=0;r<3;++r){int64_t sum=0;for(unsigned c=0;c<3;++c){int32_t v=output->matrix[r*3+c];if(v<-131072||v>131072)return -1;sum+=v;}if(sum<16000||sum>16800)return -1;}
 return 0;
}

__attribute__((visibility("default")))
int talkman_srgb_query(unsigned sensor, const struct color_original_request *input,
                       struct color_srgb_reply *output)
{
 if(!input||(input->magic!=COLOR_ORIGINAL_VIEW_MAGIC&&input->magic!=COLOR_ORIGINAL_STILL_MAGIC))
  return -1;
 const uint32_t magic=input->magic==COLOR_ORIGINAL_STILL_MAGIC?COLOR_SRGB_STILL_MAGIC:COLOR_SRGB_VIEW_MAGIC;
 if(exchange_size(sensor,input,sizeof(*input),magic,output,sizeof(*output)))
  return -1;
 return validate_original_matrix(&output->plain);
}

__attribute__((visibility("default")))
int talkman_original_color_query(unsigned sensor,const struct color_original_request *input,struct color_reply *output){
 if(!input||(input->magic!=COLOR_ORIGINAL_VIEW_MAGIC&&input->magic!=COLOR_ORIGINAL_STILL_MAGIC)||exchange_size(sensor,input,sizeof(*input),input->magic,output,sizeof(*output)))return -1;
 return validate_original_matrix(output);
}
