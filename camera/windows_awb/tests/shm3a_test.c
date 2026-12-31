/* NOT 1:1 with Windows. Real bridges, worker dispatch and seqpacket I/O.
 * Do not start device main or map any target code. Validation cases fail
 * before construction/solve. Successful transport cases use wire fixtures. */
#define _GNU_SOURCE
#include <assert.h>
#include <dirent.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/system_properties.h>
#include "../../windows_aec/tone_diag_gate.h"
#include "../../windows_aec/tone_shadow.h"
/* The unused ARM32-only tone diagnostic requires an unavailable generated
 * table. Leave it undefined. Validation AE packets always set tail_reserved. */
#define TALKMAN_ORIGINAL_TONE_SHADOW_H
extern void original_tone_shadow_frame(struct tone_shadow **,const struct talkman_aec_request *,
 struct talkman_aec_reply *) __attribute__((weak));
/* sendto is blocked here. sendmsg retains record boundaries and flags. */
static ssize_t host_send(int fd,const void *buf,size_t len,int flags){
 struct iovec part={(void *)buf,len};
 struct msghdr m={.msg_iov=&part,.msg_iovlen=1};
 return sendmsg(fd,&m,flags);
}
#define send host_send
#if __SIZEOF_POINTER__ > 4
#define va_list void *
#define vsnprintf(dst,cap,fmt,ap) ((void)(dst),(void)(fmt),(void)(ap),abort(),-1)
#endif
#include "../original_awb_worker.c"
#undef va_list
#undef vsnprintf

int run_ae(struct talkman_aec_request *,struct talkman_aec_reply *,struct talkman_micopt_lut *,const uint16_t *);
int run_wb(struct talkman_awb_request *,struct talkman_awb_reply *,struct talkman_awb_compact_reply *,struct talkman_gamma_reply *);
int follow_ae(struct talkman_aec_request *);
void stop_ae(void);
void stop_wb(void);
int fail_large;
static const char *opt;
int __system_property_get(const char *name,char *v){
 strcpy(v,!strcmp(name,"persist.vendor.camera.talkman.shm3a")?opt:"");return strlen(v);
}
int __android_log_print(int p,const char *t,const char *f,...){(void)p;(void)t;(void)f;return 0;}

enum kind {AE_BASE,AE_TOUCH,WB_FULL,GAMMA,KELVIN};
enum action {OK,VALIDATE,TIMEOUT,BAD_REPLY,OLD,FAILED_SEND,FOLLOW};
struct peer {
 struct math_client c;
 int client;
 pthread_t thread;
 enum kind kind;
 enum action action;
 unsigned count,shared;
 union math_request input;
};
static struct peer *queue[2];
static int queued,used;
int next_socket(void){assert(used<queued);return queue[used++]->client;}
static const uint16_t touch[]={4,8,16,24};
static struct talkman_aec_request ae;
static struct talkman_awb_request *wb=&ae.statistics;
struct result {
 struct talkman_micopt_packet packet;
 struct talkman_awb_reply r;
 struct talkman_awb_compact_reply full;
 struct talkman_gamma_reply gamma;
};
static void init_frame(void){
 memset(&ae,0,sizeof(ae));
 ae.magic=TALKMAN_AEC_MAGIC;ae.version=TALKMAN_AEC_VERSION;ae.sequence=7;ae.epoch=42;ae.generation=3;
 wb->magic=TALKMAN_AWB_MAGIC;wb->version=2;wb->sequence=7;wb->frame=9;
 wb->analog_q8=512;wb->digital_q8=256;
 memset(&wb->grid,0xa5,sizeof(wb->grid));memset(wb->histogram,0x3c,sizeof(wb->histogram));
}
static int frame(enum kind k,struct result *r){
 if(k<=AE_TOUCH)return run_ae(&ae,&r->packet.ae,k==AE_TOUCH?&r->packet.lut:NULL,k==AE_TOUCH?touch:NULL);
 return run_wb(wb,&r->r,k==WB_FULL?&r->full:NULL,k==GAMMA?&r->gamma:NULL);
}
static void *serve(void *arg){
 struct peer *p=arg;
 struct math_client *c=&p->c;
 union math_request *q=&p->input;
 if(p->action==OLD){
  c->channel.legacy=1;
  process_math_client(c,q);
  assert(c->fd==-1);return NULL;
 }
 if(p->shared){
  process_math_client(c,q);
  assert(c->channel.slot&&c->fd>=0&&!c->channel.sequence);
 }
 if(p->action==VALIDATE){
  c->protocol=p->kind==GAMMA?4:p->kind==WB_FULL?1:2;
  process_math_client(c,q);
  assert(c->fd>=0);
 }else for(unsigned i=0;i<p->count;i++){
  int ae_frame=p->kind<=AE_TOUCH;
  size_t len=ae_frame?(p->kind==AE_TOUCH?sizeof(q->touch):sizeof(q->ae)):sizeof(q->wb);
  ssize_t got=receive_math(&c->channel,c->fd,q);
  if(p->action==FAILED_SEND){assert(got==0);break;}
  assert(got==(ssize_t)len&&!!c->channel.slot==p->shared);
  uint32_t seq=7+2*i;
  assert(q->wb.sequence==seq);
  if(p->action==TIMEOUT){
   usleep(180000);
   assert(talkman_shm_match(&c->channel,seq));
   assert(!memcmp(c->channel.slot+1,q,len));
   assert(send_math(&c->channel,c->fd,seq,q,4)<0);break;
  }
  if(p->action==BAD_REPLY)seq++;
  if(ae_frame){
   struct talkman_micopt_packet r={.ae={.magic=TALKMAN_AEC_MAGIC,.sequence=seq,
    .frame=q->ae.statistics.frame,.generation=q->ae.generation,.epoch=q->ae.epoch}};
   memset(r.ae.original_AE,0x6a,sizeof(r.ae.original_AE));
   size_t n=sizeof(r.ae);
   if(p->kind==AE_TOUCH){r.lut.present=1;memset(r.lut.bytes,0x51,sizeof(r.lut.bytes));n=sizeof(r);}
   assert(send_math(&c->channel,c->fd,q->ae.sequence,&r,n)==(ssize_t)n);
  }else if(p->kind==GAMMA){
   struct talkman_gamma_reply r={.magic=TALKMAN_GAMMA_MAGIC,.version=1,.sequence=seq,
    .frame=q->wb.frame,.analog_q8=q->wb.analog_q8,.digital_q8=q->wb.digital_q8};
   for(unsigned j=0;j<256;j++){
    r.byte_curve[j]=j;
    for(unsigned k=0;k<3;k++)r.rgb_vfe[k*256+j]=j*257u>>4;
   }
   assert(send_math(&c->channel,c->fd,q->wb.sequence,&r,sizeof(r))==sizeof(r));
  }else{
   struct talkman_awb_reply r={.magic=TALKMAN_AWB_MAGIC,.frame=q->wb.frame,.sequence=seq,.grid_fnv=1234};
   uint32_t gains[]={300,256,320},cct=5100;
   memcpy(r.original_output+24,&cct,4);memcpy(r.original_output+44,gains,12);
   if(p->kind==KELVIN)assert(send_math(&c->channel,c->fd,seq,&r,sizeof(r))==sizeof(r));
   else{
    struct talkman_awb_compact_reply full={.magic=TALKMAN_AWB_COMPACT_MAGIC,.version=1,
     .sequence=seq,.frame=q->wb.frame,.output_bytes=113,.grid_fnv=r.grid_fnv};
    memcpy(full.original_output,r.original_output,112);full.original_output[112]=1;
    assert(send_math(&c->channel,c->fd,q->wb.sequence,&full,sizeof(full))==sizeof(full));
   }
  }
 }
 if(p->action==FOLLOW){
  c->protocol=2;
  process_math_client(c,q);assert(q->fnf.magic==TALKMAN_FNF_QUERY_MAGIC&&c->fd>=0);
  process_math_client(c,q);assert(q->gamma.magic==TALKMAN_GAMMA_MAGIC&&c->fd>=0);
 }
 close_math_client(c);return NULL;
}
static void start(struct peer *p,enum kind k,enum action action,int shared,unsigned count){
 int s[2];assert(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,s));
 *p=(struct peer){.c.fd=s[1],.client=s[0],.kind=k,.action=action,.shared=shared,.count=count};
 assert(queued<2);queue[queued++]=p;
 assert(!pthread_create(&p->thread,NULL,serve,p));
}
static void finish(struct peer *p){
 assert(!pthread_join(p->thread,NULL));assert(!p->c.channel.slot&&p->c.fd==-1);
}
static void reset(void){
 stop_ae();stop_wb();assert(used==queued);queued=used=0;
}
static void check_input(struct peer *p){
 union math_request expected={0};
 size_t n=sizeof(*wb);
 if(p->kind<=AE_TOUCH){
  expected.ae=ae;n=sizeof(ae);
  if(p->kind==AE_TOUCH){
   expected.ae.magic=TALKMAN_AEC_FRAME_MAGIC;expected.ae.version=TALKMAN_AEC_TOUCH_VERSION;
   memcpy(expected.touch.edges,touch,sizeof(touch));n=sizeof(expected.touch);
  }
 }else{
  expected.wb=*wb;
  if(p->kind==GAMMA)expected.wb.magic=TALKMAN_GAMMA_MAGIC;
  if(p->kind==WB_FULL)expected.wb.magic=TALKMAN_AWB_FULL_REQUEST_MAGIC;
 }
 assert(!memcmp(&expected,&p->input,n));
}
static void compare(enum kind k,enum action action,unsigned count){
 struct result *replies[2]={calloc(count,sizeof(struct result)),calloc(count,sizeof(struct result))};
 assert(replies[0]&&replies[1]);
 for(int shared=0;shared<2;shared++){
  init_frame();opt=shared?"1":"";fail_large=shared;
  if(action==VALIDATE)ae.tail_reserved=1;
  struct peer p;start(&p,k,action,shared,count);
  uint64_t before=wb_monotonic_us();
  for(unsigned i=0;i<count;i++){
   ae.sequence=wb->sequence=7+2*i;wb->frame=9+i;
   int rc=frame(k,replies[shared]+i);
   assert(rc==(action==VALIDATE&&k>=WB_FULL?8:0));
  }
  uint64_t after=wb_monotonic_us();
  finish(&p);reset();
  if(action==OK)check_input(&p);
  if(action==VALIDATE){
   struct result *r=replies[shared];
   assert((k<=AE_TOUCH?r->packet.ae.status:k==GAMMA?r->gamma.status:r->full.status)==1);
  }
  if(count>1)printf("%s %s %u frames %.2f us/round trip\n",
   (const char *[]){"AE","AE+touch+LUT","WB","gamma"}[k],shared?"shared":"legacy",count,(after-before)/(double)count);
 }
 assert(!memcmp(replies[0],replies[1],count*sizeof(struct result)));
 free(replies[0]);free(replies[1]);
}
static int resources(int maps){
 int n=0;
 if(maps){
  FILE *f=fopen("/proc/self/maps","r");assert(f);char line[512];
  while(fgets(line,sizeof(line),f))if(strstr(line,"memfd:talkman-shm"))n++;
  fclose(f);
 }else{
  DIR *d=opendir("/proc/self/fd");assert(d);
  while(readdir(d))n++;
  closedir(d);
 }
 return n;
}
struct link3a {struct math_client worker;struct talkman_shm producer;int fd;};
static void *offer(void *arg){
 struct link3a *l=arg;
 assert(!talkman_shm_offer(&l->producer,l->fd,TALKMAN_3A_CAPACITY));
 return NULL;
}
static void interleave(void){
 struct link3a links[8]={0};
 union math_request scratch;
 init_frame();ae.tail_reserved=1;
 for(unsigned i=0;i<8;i++){
  struct link3a *l=links+i;int pair[2];pthread_t t;
  assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,pair));
  l->fd=pair[0];l->worker.fd=pair[1];
  assert(!pthread_create(&t,NULL,offer,l));
  process_math_client(&l->worker,&scratch);assert(!pthread_join(t,NULL));
  ae.sequence=wb->sequence=11+i;ae.epoch=42+i;
  assert(!talkman_3a_send(&l->producer,l->fd,ae.sequence,&ae,sizeof(ae),NULL,0));
  assert(talkman_3a_send(&l->producer,l->fd,ae.sequence+1,&ae,sizeof(ae),NULL,0));
 }
 for(int i=7;i>=0;i--){
  struct link3a *l=links+i;struct talkman_aec_reply r;
  process_math_client(&l->worker,&scratch);
  assert(recv(l->fd,&r,sizeof(r),MSG_TRUNC)==sizeof(r));
  assert(r.status==1&&r.sequence==11u+i&&r.epoch==42u+i);
  assert(!talkman_shm_complete(&l->producer,r.sequence));
  /* Repeat, stale, changed slot, wrong payload sequence, short or overlong. */
  uint32_t seq=i==0?r.sequence:i==1?r.sequence-1:r.sequence+2;
  ae.sequence=wb->sequence=seq;
  if(i==3)ae.sequence++;
  if(i==4)wb->sequence++;
  struct talkman_shm_msg msg;
  assert(!talkman_shm_publish(&l->producer,&msg,seq,&ae,sizeof(ae),NULL,0));
  if(i==2)__atomic_store_n(l->producer.slot,seq+1,__ATOMIC_RELEASE);
  if(i==5)msg.bytes--;
  if(i==6)msg.bytes=TALKMAN_3A_CAPACITY+1;
  if(i==7)msg.bytes=sizeof(struct talkman_aec_touch_request);
  assert(send(l->fd,&msg,sizeof(msg),MSG_NOSIGNAL)==sizeof(msg));
  process_math_client(&l->worker,&scratch);
  assert(l->worker.fd==-1&&!l->worker.channel.slot);
  talkman_3a_close(&l->producer,&l->fd);
 }
 puts("PASS eight interleaved clients, pending, replay, stale, slot, payload and size faults");
}
void check_streams(void);
static void check_versions(void){
 static union math_request q,scratch;
 q.ae.magic=TALKMAN_AEC_MAGIC;
 for(unsigned v=1;v<=7;v++){
  q.ae.version=v;
  assert(math_ae_packet(&q,sizeof(q.ae))==(v==4||v==5));
  assert(math_ae_packet(&q,sizeof(q.touch))==(v==6));
  assert(!math_ae_packet(&q,sizeof(q.ae)-1)&&!math_ae_packet(&q,sizeof(q.touch)+1));
  if(v>3)continue;
  int pair[2];assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,pair));
  struct math_client c={.fd=pair[0]};
  size_t n=v==3?sizeof(q.touch):sizeof(q.ae);
  assert(send(pair[1],&q,n,MSG_NOSIGNAL)==(ssize_t)n);
  process_math_client(&c,&scratch);
  assert(c.fd==-1);
  close(pair[1]);
 }
}
int __wrap_main(void){
 check_streams();check_versions();
 puts("PASS preview/video/still/stop, v1-3 rejected, v4-6 lengths");
 int fds=resources(0),maps=resources(1);
 struct peer p,b;struct result r={0};
 init_frame();
 for(int k=AE_BASE;k<=GAMMA;k++){
  opt=k%2?"01":"";fail_large=1;start(&p,k,FAILED_SEND,0,1);
  assert(frame(k,&r)==(k<=AE_TOUCH?3:8));finish(&p);reset();
  compare(k,VALIDATE,1);compare(k,OK,1000);
  opt="1";fail_large=0;start(&p,k,OLD,0,1);start(&b,k,OK,0,1);
  init_frame();assert(!frame(k,&r));finish(&p);finish(&b);check_input(&b);reset();
  start(&p,k,BAD_REPLY,1,1);assert(frame(k,&r)==(k<=AE_TOUCH?3:8));finish(&p);reset();
 }
 puts("PASS ENOBUFS, mixed peers, bad replies, real validation replies and success fixtures byte-identical");
 start(&p,KELVIN,OK,0,1);assert(!frame(KELVIN,&r));finish(&p);check_input(&p);reset();
 start(&p,AE_BASE,FOLLOW,1,1);assert(!frame(AE_BASE,&r));assert(follow_ae(&ae));finish(&p);reset();
 puts("PASS one-shot WB legacy, inline FnF and gamma queries");
 for(int k=AE_BASE;k<=WB_FULL;k+=2){
  init_frame();start(&p,k,TIMEOUT,1,1);
  assert(frame(k,&r)==(k==AE_BASE?3:8));
  wb->grid.h=12;start(&b,k,OK,1,1);
  assert(!frame(k,&r));finish(&b);check_input(&b);finish(&p);reset();
 }
 puts("PASS timeout, abandoned slot unchanged through reconnect, late send refused");
 interleave();
 assert(fds==resources(0)&&maps==resources(1));
 puts("PASS fd delta 0, mapping delta 0");
 return 0;
}
