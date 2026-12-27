#ifndef TALKMAN_AF_WORKER_IO_H
#define TALKMAN_AF_WORKER_IO_H

#include <errno.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

/* NOT 1:1 with Windows: prompt replacement of an idle/orphaned client and
 * bounded send timeout when persist.camera.talkman.afretry=1. When
 * allow_replace is 0, behaviour stays identical to the blocking recv() loop. */
enum {
 AF_WORKER_WAIT_READY = 0,
 AF_WORKER_WAIT_CONTINUE = 1,
 AF_WORKER_WAIT_REPLACED = 2,
 AF_WORKER_WAIT_ERROR = -1,
};

static inline void af_worker_set_send_timeout(int client,unsigned timeout_ms)
{
 struct timeval t={.tv_sec=(time_t)(timeout_ms/1000u),
                   .tv_usec=(suseconds_t)((timeout_ms%1000u)*1000u)};
 (void)setsockopt(client,SOL_SOCKET,SO_SNDTIMEO,&t,sizeof(t));
}

static inline int af_worker_wait_client(int server,int client,uid_t camera_uid,
    int allow_replace,int *replacement_fd,struct ucred *replacement_peer,
    int *poll_error)
{
 *replacement_fd=-1;
 *poll_error=0;
 if(!allow_replace)return AF_WORKER_WAIT_READY;
 struct pollfd fds[2]={{.fd=client,.events=POLLIN},{.fd=server,.events=POLLIN}};
 int rc=poll(fds,2,-1);
 if(rc<0){
  *poll_error=errno;
  return *poll_error==EINTR?AF_WORKER_WAIT_CONTINUE:AF_WORKER_WAIT_ERROR;
 }
 if(fds[0].revents&(POLLIN|POLLHUP|POLLERR|POLLNVAL))return AF_WORKER_WAIT_READY;
 if(fds[1].revents&POLLIN){
  int next=accept4(server,NULL,NULL,SOCK_CLOEXEC);
  if(next<0){
   int err=errno;
   if(err==EINTR||err==EAGAIN||err==EWOULDBLOCK||err==ECONNABORTED)
    return AF_WORKER_WAIT_CONTINUE;
   *poll_error=err;
   return AF_WORKER_WAIT_ERROR;
  }
  struct ucred peer={0};
  socklen_t length=sizeof(peer);
  if(getsockopt(next,SOL_SOCKET,SO_PEERCRED,&peer,&length)||
     (peer.uid!=0&&peer.uid!=camera_uid)){
   close(next);
   return AF_WORKER_WAIT_CONTINUE;
  }
  *replacement_fd=next;
  *replacement_peer=peer;
  return AF_WORKER_WAIT_REPLACED;
 }
 return AF_WORKER_WAIT_CONTINUE;
}

static inline ssize_t af_worker_send_reply(int client,const void *reply,size_t bytes,
    int retry_eintr_extra,int *send_error)
{
 const unsigned max_eintr=retry_eintr_extra?4u:1u;
 unsigned interrupted=0;
 ssize_t sent;
 for(;;){
  sent=send(client,reply,bytes,MSG_NOSIGNAL);
  *send_error=sent<0?errno:0;
  if(*send_error!=EINTR||interrupted++>=max_eintr)break;
 }
 return sent;
}

#endif
