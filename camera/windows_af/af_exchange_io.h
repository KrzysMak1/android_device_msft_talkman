#ifndef TALKMAN_AF_EXCHANGE_IO_H
#define TALKMAN_AF_EXCHANGE_IO_H

#include <errno.h>
#include <stddef.h>
#include <sys/socket.h>
#include "af_protocol.h"
#include "../talkman_shm_channel.h"

/* A sequenced-packet transport owns only the current request/reply. EINTR
 * means the interrupted local operation did not transfer a packet. Repeat
 * that operation at most once; never resend after a successful send or
 * reconnect an in-progress engine request. Preserve the existing timeout. */
struct af_exchange_io {
 ssize_t sent,received;
 int send_error,receive_error,receive_attempted;
 unsigned send_interrupted,receive_interrupted;
};

static inline int af_exchange_io(int fd,const void *wire,size_t wire_bytes,
    const struct msghdr *message,size_t expected_bytes,void *reply,
    size_t reply_bytes,struct af_exchange_io *io)
{
 *io=(struct af_exchange_io){.sent=-1,.received=-1};
 for(;;){
  io->sent=message?sendmsg(fd,message,MSG_NOSIGNAL):send(fd,wire,wire_bytes,MSG_NOSIGNAL);
  io->send_error=io->sent<0?errno:0;
  if(io->send_error!=EINTR||io->send_interrupted++)break;
 }
 if(io->sent!=(ssize_t)expected_bytes)return -1;
 io->receive_attempted=1;
 for(;;){
  io->received=recv(fd,reply,reply_bytes,MSG_TRUNC);
  io->receive_error=io->received<0?errno:0;
  if(io->receive_error!=EINTR||io->receive_interrupted++)break;
 }
 return io->received==(ssize_t)reply_bytes?0:-1;
}

/* NOT 1:1 with Windows: only the request changes. Return the actual
 * datagram length to RE16_AF_IO. Never expose a stale/partial status. */
static inline int af_exchange_request(int fd,struct talkman_shm *c,uint32_t seq,
    const void *wire,size_t *bytes,const void *phase,size_t tail,
    void *reply,size_t reply_bytes,struct af_exchange_io *io)
{
 if(c->slot){
  struct talkman_shm_msg msg;
  *io=(struct af_exchange_io){.sent=-1,.received=-1,.send_error=EPROTO};
  if(talkman_shm_publish(c,&msg,seq,wire,*bytes,phase,tail))return -1;
  *bytes=sizeof(msg);
  if(af_exchange_io(fd,&msg,sizeof(msg),NULL,*bytes,reply,reply_bytes,io)||
     talkman_shm_complete(c,((struct af_reply *)reply)->sequence)){
   memset(reply,0,reply_bytes);
   if(!io->send_error&&!io->receive_error)io->receive_error=EPROTO;
   return -1;
  }
  return 0;
 }
 if(tail){
  struct iovec iov[]={{(void *)wire,*bytes},{(void *)phase,tail}};
  struct msghdr message={.msg_iov=iov,.msg_iovlen=2};
  *bytes+=tail;
  return af_exchange_io(fd,NULL,0,&message,*bytes,reply,reply_bytes,io);
 }
 return af_exchange_io(fd,wire,*bytes,NULL,*bytes,reply,reply_bytes,io);
}
#endif
