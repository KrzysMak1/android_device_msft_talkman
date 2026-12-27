#ifndef TALKMAN_3A_IO_H
#define TALKMAN_3A_IO_H

/* NOT 1:1 with Windows. One stage-2 slot per authenticated math socket.
 * Only a pre-frame EOF from a legacy worker permits a fresh legacy socket. */
#include "talkman_shm_channel.h"
#include <sys/system_properties.h>
#include <sys/time.h>
#include <sys/un.h>
#include <android/log.h>

#define TALKMAN_3A_CAPACITY 128768u
static inline int talkman_3a_enabled(void){
 char value[PROP_VALUE_MAX]={0};
 return __system_property_get("persist.vendor.camera.talkman.shm3a",value)==1&&value[0]=='1';
}
static inline void talkman_3a_close(struct talkman_shm *channel,int *fd){
 talkman_shm_close(channel);
 if(*fd>=0)close(*fd);
 *fd=-1;
}
static inline int talkman_3a_connect(struct talkman_shm *channel,int *fd,const char *path,int streaming){
 for(int attempt=0;;++attempt){
  *fd=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);if(*fd<0)return 1;
  struct timeval timeout={0,100000};
  int rx=setsockopt(*fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));
  int tx=setsockopt(*fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout));
  struct sockaddr_un a={.sun_family=AF_UNIX};strcpy(a.sun_path,path);
  struct ucred peer;socklen_t length=sizeof(peer);
  if(connect(*fd,(void *)&a,sizeof(a))||getsockopt(*fd,SOL_SOCKET,SO_PEERCRED,&peer,&length)||peer.uid!=1006){
   talkman_3a_close(channel,fd);return 2;
  }
  if(attempt||!streaming||!talkman_3a_enabled())return 0;
  if(rx||tx){talkman_3a_close(channel,fd);return 2;}
  int rc=talkman_shm_offer(channel,*fd,TALKMAN_3A_CAPACITY);
  __android_log_print(ANDROID_LOG_INFO,"Talkman3A","SHM3A socket=%s result=%d",path,rc);
  if(!rc)return 0;
  talkman_3a_close(channel,fd);
  if(rc<0)return 2;
 }
}
static inline int talkman_3a_send(struct talkman_shm *channel,int fd,uint32_t sequence,
 const void *base,size_t bytes,const void *extra,size_t tail){
 if(channel->slot){
  struct talkman_shm_msg msg;
  if(!sequence||talkman_shm_publish(channel,&msg,sequence,base,bytes,extra,tail))return -1;
  return send(fd,&msg,sizeof(msg),MSG_NOSIGNAL)==sizeof(msg)?0:-1;
 }
 if(!tail)return send(fd,base,bytes,MSG_NOSIGNAL)==(ssize_t)bytes?0:-1;
 struct iovec parts[2]={{(void *)base,bytes},{(void *)extra,tail}};
 struct msghdr message={.msg_iov=parts,.msg_iovlen=2};
 return sendmsg(fd,&message,MSG_NOSIGNAL)==(ssize_t)(bytes+tail)?0:-1;
}
#endif
