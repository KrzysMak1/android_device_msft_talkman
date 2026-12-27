/* Optional platform shim for hosts denying bind(). Single in-process
 * listener. Queue the real seqpacket endpoint for poll()/accept4(). */
#define _GNU_SOURCE
#define TALKMAN_SOCKETPAIR_HOST
#include <errno.h>
#include <poll.h>
#include <assert.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

static int listener_write;
static int host_bind(int server)
{
 int p[2];
 assert(!pipe(p));
 assert(dup3(p[0],server,O_CLOEXEC)==server);
 close(p[0]);
 listener_write=p[1];
 return 0;
}
static int host_connect(int client)
{
 int pair[2];
 assert(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair));
 assert(dup3(pair[0],client,O_CLOEXEC)==client);
 close(pair[0]);
 assert(write(listener_write,&pair[1],sizeof(int))==sizeof(int));
 return 0;
}
static int host_accept(int server)
{
 int client;
 assert(read(server,&client,sizeof(client))==sizeof(client));
 return client;
}
/* get/setsockopt are denied too. Poll for the bridge timeout. */
static int host_getsockopt(int fd,int level,int opt,void *out,socklen_t *len)
{
 (void)fd;
 assert(level==SOL_SOCKET&&opt==SO_PEERCRED&&*len==sizeof(struct ucred));
 *(struct ucred *)out=(struct ucred){getpid(),getuid(),getgid()};
 return 0;
}
static int host_setsockopt(int fd,int level,int opt,const void *in,socklen_t len)
{
 (void)fd;(void)level;(void)opt;(void)in;(void)len;
 return 0;
}
/* send() uses the denied sendto syscall here. */
static ssize_t host_send(int fd,const void *buf,size_t len,int flags)
{
 struct iovec iov={(void *)buf,len};
 struct msghdr m={.msg_iov=&iov,.msg_iovlen=1};
 return sendmsg(fd,&m,flags);
}
#define send host_send
#define getsockopt host_getsockopt
#define setsockopt host_setsockopt
#define bind(fd,address,len) host_bind(fd)
#define listen(fd,backlog) (0)
#define connect(fd,address,len) host_connect(fd)
#define accept4(fd,address,len,flags) host_accept(fd)
