#ifndef TALKMAN_SHM_CHANNEL_H
#define TALKMAN_SHM_CHANNEL_H

/* NOT 1:1 with Windows: one synchronous request slot per authenticated
 * SOCK_SEQPACKET connection. The producer MUST abandon both mapping and
 * socket on any error, including timeout. Only a validated reply returns
 * ownership. The consumer snapshots into its normal private receive buffer
 * (the engine may modify it) and finishes all checks before replying. */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>

#define TALKMAN_SHM_V1 0x314d4853u
#define TALKMAN_SHM_SEALS (F_SEAL_SHRINK|F_SEAL_GROW|F_SEAL_SEAL)
struct talkman_shm_msg {uint32_t magic,sequence,bytes;};
struct talkman_shm {
 uint32_t *slot;
 size_t capacity;
 uint32_t sequence;
 int legacy,pending;
};

static inline void talkman_shm_close(struct talkman_shm *c)
{
 if(c->slot)munmap(c->slot,sizeof(*c->slot)+c->capacity);
 *c=(struct talkman_shm){0};
}

static inline int talkman_shm_match(const struct talkman_shm *c,uint32_t seq)
{
 return seq==c->sequence&&__atomic_load_n(c->slot,__ATOMIC_ACQUIRE)==seq;
}

/* Return 1 only for a stage-1 peer closing on the unknown packet size.
 * No engine command has been sent yet. Never downgrade a failed frame. */
static inline int talkman_shm_offer(struct talkman_shm *c,int socket_fd,size_t capacity)
{
 size_t size=sizeof(*c->slot)+capacity;
 int fd=memfd_create("talkman-shm",MFD_CLOEXEC|MFD_ALLOW_SEALING);
 if(fd<0)return -1;
 int rc=-1;
 if(!ftruncate(fd,size)&&!fcntl(fd,F_ADD_SEALS,TALKMAN_SHM_SEALS)){
  void *p=mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
  if(p!=MAP_FAILED){
   c->slot=p;c->capacity=capacity;
   struct talkman_shm_msg hello={TALKMAN_SHM_V1,0,capacity};
   struct iovec iov={&hello,sizeof(hello)};
   union {struct cmsghdr align;char buf[CMSG_SPACE(sizeof(int))];} control={0};
   struct msghdr m={.msg_iov=&iov,.msg_iovlen=1,.msg_control=control.buf,.msg_controllen=sizeof(control.buf)};
   struct cmsghdr *h=CMSG_FIRSTHDR(&m);
   h->cmsg_level=SOL_SOCKET;h->cmsg_type=SCM_RIGHTS;h->cmsg_len=CMSG_LEN(sizeof(fd));
   memcpy(CMSG_DATA(h),&fd,sizeof(fd));
   ssize_t n=sendmsg(socket_fd,&m,MSG_NOSIGNAL);
   if(n<0&&errno==EINTR)n=sendmsg(socket_fd,&m,MSG_NOSIGNAL);
   if(n==sizeof(hello)){
    uint32_t ack;
    n=recv(socket_fd,&ack,sizeof(ack),MSG_TRUNC);
    if(n<0&&errno==EINTR)n=recv(socket_fd,&ack,sizeof(ack),MSG_TRUNC);
    if(!n)rc=1;
    else if(n==sizeof(ack)&&ack==TALKMAN_SHM_V1)rc=0;
   }
  }
 }
 close(fd);
 if(rc)talkman_shm_close(c);
 return rc;
}

/* First packet may instead be an unchanged legacy request. Consume all
 * delivered rights even on malformed/truncated control data (CMSG_SPACE
 * for one int can hold two on LP64). Validate seals BEFORE size. */
#define TALKMAN_SHM_READY (-2)
static inline ssize_t talkman_shm_accept(struct talkman_shm *c,int client,void *dst,size_t capacity)
{
 struct iovec iov={dst,capacity};
 union {struct cmsghdr align;char buf[CMSG_SPACE(sizeof(int))];} control;
 struct msghdr m={.msg_iov=&iov,.msg_iovlen=1,.msg_control=control.buf,.msg_controllen=sizeof(control.buf)};
 ssize_t n=recvmsg(client,&m,MSG_TRUNC|MSG_CMSG_CLOEXEC);
 if(n<0)return n;
 int fd=-1,bad=m.msg_flags&MSG_CTRUNC;
 for(struct cmsghdr *h=CMSG_FIRSTHDR(&m);h;h=CMSG_NXTHDR(&m,h)){
  if(h->cmsg_level!=SOL_SOCKET||h->cmsg_type!=SCM_RIGHTS){bad=1;continue;}
  for(size_t i=0;i+sizeof(int)<=h->cmsg_len-CMSG_LEN(0);i+=sizeof(int)){
   int f;memcpy(&f,(char *)CMSG_DATA(h)+i,sizeof(f));
   if(fd<0)fd=f;else{close(f);bad=1;}
  }
 }
 struct talkman_shm_msg hello;
 if(!bad&&fd<0&&n!=sizeof(hello)){c->legacy=1;return n;}
 size_t size=sizeof(*c->slot)+capacity;
 struct stat st;
 int seals=fd<0?-1:fcntl(fd,F_GET_SEALS);
 if(!bad&&n==sizeof(hello)&&seals>=0&&(seals&TALKMAN_SHM_SEALS)==TALKMAN_SHM_SEALS&&
    !fstat(fd,&st)&&S_ISREG(st.st_mode)&&st.st_size==(off_t)size){
  memcpy(&hello,dst,sizeof(hello));
  if(hello.magic==TALKMAN_SHM_V1&&!hello.sequence&&hello.bytes==capacity){
   void *p=mmap(NULL,size,PROT_READ,MAP_SHARED,fd,0);
   if(p!=MAP_FAILED){c->slot=p;c->capacity=capacity;}
  }
 }
 if(fd>=0)close(fd);
 uint32_t ack=c->slot?TALKMAN_SHM_V1:0;
 ssize_t sent=send(client,&ack,sizeof(ack),MSG_NOSIGNAL);
 if(sent<0&&errno==EINTR)sent=send(client,&ack,sizeof(ack),MSG_NOSIGNAL);
 if(c->slot&&sent==sizeof(ack))return TALKMAN_SHM_READY;
 errno=EPROTO;return -1;
}

static inline int talkman_shm_publish(struct talkman_shm *c,struct talkman_shm_msg *msg,
    uint32_t seq,const void *base,size_t bytes,const void *extra,size_t tail)
{
 if(c->pending||!talkman_shm_match(c,c->sequence)||bytes>c->capacity||tail>c->capacity-bytes)return -1;
 uint8_t *dst=(uint8_t *)(c->slot+1);
 memcpy(dst,base,bytes);
 if(tail)memcpy(dst+bytes,extra,tail);
 c->sequence=seq;c->pending=1;
 __atomic_store_n(c->slot,seq,__ATOMIC_RELEASE);
 *msg=(struct talkman_shm_msg){TALKMAN_SHM_V1,seq,bytes+tail};
 return 0;
}

static inline int talkman_shm_complete(struct talkman_shm *c,uint32_t reply_seq)
{
 if(!c->pending||!talkman_shm_match(c,reply_seq))return -1;
 c->pending=0;
 return 0;
}

/* NOT 1:1 with Windows. 3A also carries small inline queries on this socket. */
static inline ssize_t talkman_shm_snapshot(struct talkman_shm *c,struct talkman_shm_msg msg,
 void *dst,size_t capacity)
{
 if(msg.magic==TALKMAN_SHM_V1&&msg.bytes&&msg.bytes<=capacity&&msg.bytes<=c->capacity){
  c->sequence=msg.sequence;
  if(talkman_shm_match(c,msg.sequence)){
   memcpy(dst,c->slot+1,msg.bytes);
   if(talkman_shm_match(c,msg.sequence))return msg.bytes;
  }
 }
 errno=EPROTO;return -1;
}
static inline ssize_t talkman_shm_receive(struct talkman_shm *c,int client,void *dst,size_t capacity)
{
 if(c->legacy)return recv(client,dst,capacity,MSG_TRUNC);
 if(!c->slot)return talkman_shm_accept(c,client,dst,capacity);
 struct talkman_shm_msg msg;
 ssize_t n=recv(client,&msg,sizeof(msg),MSG_TRUNC);
 if(n<=0)return n;
 if(n!=sizeof(msg)){errno=EPROTO;return -1;}
 return talkman_shm_snapshot(c,msg,dst,capacity);
}
#endif
