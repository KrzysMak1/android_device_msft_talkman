/* Real AF client I/O, worker receive/send and process_af validation. Never
 * load the target engine or emulate it. --wrap=main skips device startup. */
#define _GNU_SOURCE
#include <assert.h>
#include <dirent.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef TALKMAN_SOCKETPAIR_HOST
static ssize_t host_send(int fd,const void *buf,size_t len,int flags)
{
 struct iovec iov={(void *)buf,len};
 struct msghdr m={.msg_iov=&iov,.msg_iovlen=1};
 return sendmsg(fd,&m,flags);
}
#define send host_send
#endif

#include "../af_flat_guard.h"
/* Unused ARM32 platform formatter in native_lsc_worker.c. */
#if __SIZEOF_POINTER__ > 4
#define va_list void *
#define vsnprintf(dst,cap,fmt,ap) ((void)(dst),(void)(fmt),(void)(ap),abort(),-1)
#endif
#include "../original_af_worker.c"
#undef va_list
#undef vsnprintf
#include "../af_exchange_io.h"

int __system_property_get(const char *name,char *v){(void)name;*v=0;return 0;}
int __android_log_print(int p,const char *t,const char *f,...){(void)p;(void)t;(void)f;return 0;}
void af_posture_read(struct af_posture_sample *s){(void)s;abort();}
void af_posture_stop(void){abort();}
void af_posture_shutdown(void){abort();}

struct packet {struct af_rgb_request q;struct af_pd_sample pd;};
static struct packet input;
static struct af_rgb_reply replies[2][4];
static uint64_t ns(void){
 struct timespec t;assert(!clock_gettime(CLOCK_MONOTONIC,&t));
 return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}
static void *consumer(void *arg)
{
 int fd=*(int *)arg;
 struct talkman_shm c={0};
 struct packet p;
 struct original_af_engine engine={0};
 struct original_histogram_engine hist={0};
 /* Pre-existing statistics storage avoids invoking the target constructor.
  * Deliberately invalid motion/RGB is rejected before any engine access. */
 uint32_t scratch=0;
 engine.rgb_statistics=(uintptr_t)&scratch;
 for(;;){
  ssize_t n=talkman_shm_receive(&c,fd,&p,sizeof(p));
  if(n==TALKMAN_SHM_READY)continue;
  if(!n)break;
  int rgb=n>=(ssize_t)sizeof(p.q);
  size_t base=rgb?sizeof(p.q):sizeof(p.q.base);
  assert(n==(ssize_t)base||n==(ssize_t)(base+sizeof(p.pd)));
  struct af_request *q=&p.q.base;
  struct af_pd_sample sample;
  const struct af_pd_sample *phase=NULL;
  if((size_t)n>base){
   memcpy(&sample,(char *)&p+base,sizeof(sample));
   phase=&sample;
  }
  if(q->frame<=4){
   assert(!memcmp(&p.q,&input.q,base));
   if(phase)assert(!memcmp(phase,&input.pd,sizeof(*phase)));
  }
  assert(!c.slot||talkman_shm_match(&c,q->sequence));
  struct af_rgb_reply r={.base={.magic=TALKMAN_AF_MAGIC,.sequence=q->sequence,.frame=q->frame}};
  r.base.status=process_af(&engine,&hist,q,&r.base,rgb?&p.q.rgb:NULL,&r,phase,NULL,NULL,NULL);
  assert(r.base.status==(rgb?12u:2u));
  assert(!c.slot||talkman_shm_match(&c,r.base.sequence));
  int err;
  size_t len=rgb?sizeof(r):sizeof(r.base);
  assert(af_worker_send_reply(fd,&r,len,1,&err)==(ssize_t)len);
 }
 talkman_shm_close(&c);
 close(fd);
 return NULL;
}
static void run(int shared,unsigned count)
{
 int pair[2];assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,pair));
 pthread_t thread;assert(!pthread_create(&thread,NULL,consumer,&pair[1]));
 struct talkman_shm c={0};
 if(shared)assert(!talkman_shm_offer(&c,pair[0],sizeof(input)));
 uint64_t start=0;
 for(unsigned i=0;i<count+100;++i){
  if(i==100)start=ns();
  unsigned kind=i%4;
  int rgb=kind&2;
  size_t bytes=rgb?sizeof(input.q):sizeof(input.q.base);
  size_t tail=(kind&1)?sizeof(input.pd):0;
  struct af_request *q=&input.q.base;
  q->frame=q->sequence=i+1;
  q->version=rgb?TALKMAN_AF_RGB_VERSION:TALKMAN_AF_VERSION;
  struct af_rgb_reply reply={0};
  struct af_exchange_io io;
  assert(!af_exchange_request(pair[0],&c,q->sequence,&input.q,&bytes,&input.pd,tail,
         &reply,rgb?sizeof(reply):sizeof(reply.base),&io));
  assert(reply.base.sequence==i+1&&reply.base.frame==i+1);
  assert(io.sent==(ssize_t)(shared?12:(rgb?145064:20592)+tail));
  if(i<4)replies[shared][i]=reply;
 }
 uint64_t elapsed=ns()-start;
 talkman_shm_close(&c);close(pair[0]);
 assert(!pthread_join(thread,NULL));
 printf("%s %u mixed requests %.2f us/round trip\n",shared?"shared":"legacy",count,elapsed/1000./count);
}

static unsigned resources(int maps)
{
 unsigned count=0;
 if(maps){
  FILE *f=fopen("/proc/self/maps","r");assert(f);
  char line[512];
  while(fgets(line,sizeof(line),f))if(strstr(line,"memfd:talkman-shm"))++count;
  fclose(f);
 }else{
  DIR *d=opendir("/proc/self/fd");assert(d);
  while(readdir(d))++count;
  closedir(d);
 }
 return count;
}

static void invalid_offer(int count,int delta,int seals)
{
 int pair[2];assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,pair));
 int fd=memfd_create("bad",MFD_ALLOW_SEALING);
 assert(fd>=0&&!ftruncate(fd,(off_t)sizeof(input)+4+delta));
 assert(!fcntl(fd,F_ADD_SEALS,seals));
 struct talkman_shm_msg hello={TALKMAN_SHM_V1,0,sizeof(input)};
 struct iovec iov={&hello,sizeof(hello)};
 union {struct cmsghdr align;char buf[CMSG_SPACE(3*sizeof(int))];} control={0};
 struct msghdr m={.msg_iov=&iov,.msg_iovlen=1};
 if(count){
  m.msg_control=control.buf;m.msg_controllen=CMSG_SPACE(count*sizeof(int));
  struct cmsghdr *h=CMSG_FIRSTHDR(&m);
  h->cmsg_level=SOL_SOCKET;h->cmsg_type=SCM_RIGHTS;h->cmsg_len=CMSG_LEN(count*sizeof(int));
  int fds[]={fd,fd,fd};
  memcpy(CMSG_DATA(h),fds,count*sizeof(int));
 }
 assert(sendmsg(pair[0],&m,0)==sizeof(hello));close(fd);
 struct talkman_shm c={0};
 struct packet p;
 assert(talkman_shm_receive(&c,pair[1],&p,sizeof(p))==-1&&errno==EPROTO&&!c.slot);
 close(pair[0]);close(pair[1]);
}

struct endpoint {int fd;struct talkman_shm c;};
static void *accept_one(void *arg)
{
 struct endpoint *e=arg;
 struct packet p;
 assert(talkman_shm_receive(&e->c,e->fd,&p,sizeof(p))==TALKMAN_SHM_READY);
 return NULL;
}
static void lifecycle(void)
{
 unsigned fds=resources(0),maps=resources(1);
 assert(!maps);
 invalid_offer(1,-1,TALKMAN_SHM_SEALS);
 invalid_offer(1,1,TALKMAN_SHM_SEALS);
 invalid_offer(1,0,F_SEAL_GROW|F_SEAL_SEAL);
 invalid_offer(0,0,0);
 invalid_offer(2,0,TALKMAN_SHM_SEALS);
 invalid_offer(3,0,TALKMAN_SHM_SEALS);
 assert(resources(0)==fds&&resources(1)==maps);
 puts("PASS: short/long, no SHRINK, missing, duplicate and truncated rights refused");
 for(unsigned i=0;i<1000;++i){
  int pair[2];assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,pair));
  struct endpoint e={.fd=pair[1]};
  struct talkman_shm c={0};
  pthread_t t;assert(!pthread_create(&t,NULL,accept_one,&e));
  assert(!talkman_shm_offer(&c,pair[0],sizeof(input)));
  assert(!pthread_join(t,NULL));
  assert(!*c.slot&&e.c.slot!=c.slot);
  if(!i)assert(resources(1)==2&&resources(0)==fds+2);
  struct talkman_shm_msg msg;
  assert(!talkman_shm_publish(&c,&msg,42,&input,sizeof(input),NULL,0));
  assert(talkman_shm_publish(&c,&msg,43,&input,1,NULL,0)<0);
  if(i%3==0)msg.sequence++;
  if(i%3==1)msg.bytes++;
  assert(send(pair[0],&msg,sizeof(msg),MSG_NOSIGNAL)==sizeof(msg));
  struct packet p;
  ssize_t n=talkman_shm_receive(&e.c,e.fd,&p,sizeof(p));
  if(i%3==2){
   assert(n==sizeof(p)&&!memcmp(&input,&p,sizeof(p)));
   assert(talkman_shm_complete(&c,43)<0);
   __atomic_store_n(c.slot,43,__ATOMIC_RELEASE);
   assert(!talkman_shm_match(&e.c,42)&&talkman_shm_complete(&c,42)<0);
  }else assert(n<0&&errno==EPROTO);
  talkman_shm_close(&c);close(pair[0]);
  assert(e.c.slot[0]==(i%3==2?43u:42u));
  talkman_shm_close(&e.c);close(pair[1]);
 }
 assert(resources(0)==fds&&resources(1)==maps);
 printf("PASS: 1000 reconnects, fd delta 0, mapping delta 0, sequence/length/ownership faults rejected\n");

 int pair[2];assert(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,pair));
 fflush(stdout);
 pid_t pid=fork();assert(pid>=0);
 if(!pid){
  close(pair[0]);
  struct endpoint e={.fd=pair[1]};
  accept_one(&e);
  _exit(0); /* worker dies without unmapping */
 }
 close(pair[1]);
 struct talkman_shm c={0};assert(!talkman_shm_offer(&c,pair[0],sizeof(input)));
 int status;assert(waitpid(pid,&status,0)==pid&&WIFEXITED(status)&&!WEXITSTATUS(status));
 struct af_exchange_io io;struct af_rgb_reply r;
 size_t bytes=sizeof(input.q);
 assert(af_exchange_request(pair[0],&c,1,&input.q,&bytes,NULL,0,&r,sizeof(r),&io)<0);
 talkman_shm_close(&c);close(pair[0]);
 assert(resources(0)==fds&&resources(1)==maps);
 puts("PASS: worker exit, transport failure and teardown");
}

int __wrap_main(void)
{
 input.q.base=(struct af_request){.magic=TALKMAN_AF_MAGIC,.command=2,.physical=900,
     .flags=8,.motion={{NAN}},.zoom=1,.viewport={0,0,1,1}};
 memset(&input.q.base.bf,0x55,sizeof(input.q.base.bf));
 memset(&input.q.rgb,0x33,sizeof(input.q.rgb));
 memset(&input.pd,0x77,sizeof(input.pd));
 run(0,4000);run(1,4000);
 assert(!memcmp(replies[0],replies[1],sizeof(replies[0])));
 puts("PASS: identical inputs and real worker validation replies, all four sizes");
 lifecycle();
 return 0;
}
