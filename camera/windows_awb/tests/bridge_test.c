/* Compile twice, once for each real bridge. Only platform I/O is adapted.
 * NOT 1:1 with Windows. Exercise the Android transport on host sockets. */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <poll.h>

extern int next_socket(void);
extern int fail_large;
static int test_socket(int domain,int type,int protocol){
 assert(domain==AF_UNIX&&type==(SOCK_SEQPACKET|SOCK_CLOEXEC)&&!protocol);
 return next_socket();
}
static int test_peer(int fd,int level,int opt,void *out,socklen_t *len){
 (void)fd;
 assert(level==SOL_SOCKET&&opt==SO_PEERCRED&&*len==sizeof(struct ucred));
 ((struct ucred *)out)->uid=1006;return 0;
}
static ssize_t test_sendmsg(int fd,const struct msghdr *m,int flags){
 size_t n=0;
 for(size_t i=0;i<m->msg_iovlen;++i)n+=m->msg_iov[i].iov_len;
 if(fail_large&&n>4096){errno=ENOBUFS;return -1;}
 return sendmsg(fd,m,flags);
}
static ssize_t test_send(int fd,const void *buf,size_t len,int flags){
 struct iovec iov={(void *)buf,len};
 struct msghdr m={.msg_iov=&iov,.msg_iovlen=1};
 return test_sendmsg(fd,&m,flags);
}
#define socket test_socket
#define getsockopt test_peer
static inline int test_setsockopt(const void *p){return p?0:-1;}
#define setsockopt(fd,level,opt,p,len) test_setsockopt(p)
#define connect(fd,a,len) ((void)(a),0)
#define sendmsg test_sendmsg
#define send test_send
/* The sandbox denies SO_RCVTIMEO. Keep the 100 ms deadline on real sockets. */
static ssize_t test_recv(int fd,void *buf,size_t len,int flags){
 struct pollfd p={fd,POLLIN,0};
 if(!poll(&p,1,100)){errno=EAGAIN;return -1;}
 return recv(fd,buf,len,flags);
}
#define recv test_recv
#ifdef AE
#if __SIZEOF_POINTER__ > 4
#define DUCATI_CLARK_ABI_H
struct ducati_sensor_lib {
 struct {float min_gain,max_analog_gain,max_gain;uint32_t max_linecount;} aec;
 struct {uint32_t margin;} exposure_addresses;
};
#endif
#include "../../windows_aec/aec_live.c"
static struct connection c={.fd=-1};
void stop_ae(void){close_math(&c);}
int follow_ae(struct talkman_aec_request *q){
 struct talkman_gamma_reply gamma;
 fnf_stats_frame(&c,q,&(struct talkman_fnf_led){0});
 return calculate_live_gamma(&c,q,&gamma);
}
int run_ae(struct talkman_aec_request *q,struct talkman_aec_reply *r,
           struct talkman_micopt_lut *lut,const uint16_t *edges){
 return calculate(&c,q,r,lut,edges);
}
#else
int __system_property_set(const char *,const char *);
#include "../windows_awb_bridge.c"
void check_streams(void){
 static struct awb_port s;
 uint32_t preview[]={0x10001,1},video[]={0x10002,4},still[]={0x10003,3};
 assert(video_action(&s,*preview,preview,1)==1);
 assert(video_action(&s,*video,video,1)==3);
 assert(video_action(&s,*video,video,1)==3);
 assert(video_action(&s,*still,still,1)==3);
 assert(video_action(&s,*still,NULL,0)==3);
 assert(video_action(&s,*video,NULL,0)==1);
 assert(video_action(&s,*preview,NULL,0)==2);
}
static struct connection c={.fd=-1};
void stop_wb(void){close_math(&c);}
int run_wb(struct talkman_awb_request *q,struct talkman_awb_reply *r,
           struct talkman_awb_compact_reply *full,struct talkman_gamma_reply *gamma){
 return gamma?calculate_gamma(&c,0,q,gamma):calculate(&c,0,q,r,full);
}
#endif
