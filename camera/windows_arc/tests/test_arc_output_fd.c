/* Real fstat/descriptor identity on neutral local objects only. No RAW,
 * image output, service, renderer, socket or hardware is opened. */
#define _GNU_SOURCE
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "../talkman_arc_fd.h"

static const char sentinel[]="neutral";
static int create_mem(void){
    int fd=memfd_create("arc-neutral",MFD_CLOEXEC);
    assert(fd>=0&&write(fd,sentinel,sizeof sentinel)==sizeof sentinel);
    return fd;
}
static void intact(int fd){
    struct stat s;char bytes[sizeof sentinel];
    assert(!fstat(fd,&s)&&s.st_size==sizeof sentinel);
    assert(pread(fd,bytes,sizeof bytes,0)==sizeof bytes&&!memcmp(bytes,sentinel,sizeof bytes));
}
static void check_memfd_shapes(void){
    int fds[4];for(unsigned i=0;i<4;i++)fds[i]=create_mem();
    unsigned aliases=0,distinct=0;
    for(unsigned n=2;n<=4;n++)for(unsigned out=0;out<n;out++){
        struct stat observed[4];
        assert(talkman_arc_output_fd_status(fds,n,out,observed)==0);
        ++distinct;
        struct stat s;assert(!fstat(fds[out],&s));
        assert(s.st_dev==observed[out].st_dev&&s.st_ino==observed[out].st_ino);
        assert(talkman_arc_output_fd_status(fds,n,out,NULL)==0);
        for(unsigned in=0;in<n;in++)if(in!=out){
            int trial[4];memcpy(trial,fds,sizeof trial);
            trial[in]=fds[out];
            assert(talkman_arc_output_fd_status(trial,n,out,NULL)==13);++aliases;
            trial[in]=dup(fds[out]);assert(trial[in]>=0&&trial[in]!=fds[out]);
            assert(talkman_arc_output_fd_status(trial,n,out,NULL)==13);++aliases;
            intact(trial[in]);close(trial[in]);
            trial[in]=-1;
            assert(talkman_arc_output_fd_status(trial,n,out,NULL)==11);
        }
        int trial[4];memcpy(trial,fds,sizeof trial);trial[out]=-1;
        assert(talkman_arc_output_fd_status(trial,n,out,NULL)==19);
    }
    /* Repeated independent RAW inputs are not an output alias policy;
     * same name and same contents on the distinct output still pass. */
    int repeated[]={fds[0],fds[0],fds[0],fds[3]};
    assert(talkman_arc_output_fd_status(repeated,4,3,NULL)==0);
    assert(talkman_arc_output_fd_status(fds,1,0,NULL)==19);
    assert(talkman_arc_output_fd_status(fds,4,4,NULL)==19);
    assert(talkman_arc_output_fd_status(fds,5,0,NULL)==19);
    for(unsigned i=0;i<4;i++){intact(fds[i]);close(fds[i]);}
    printf("real memfds: %u distinct shapes, %u alias positions; unknown input/output and repeated inputs PASS\n",distinct,aliases);
}
static void check_reopened_inode(void){
    char dir[]="/tmp/arc-neutral-XXXXXX";assert(mkdtemp(dir));
    char path[128],alias[128],independent[128];
    assert(snprintf(path,sizeof path,"%s/a",dir)>0);
    assert(snprintf(alias,sizeof alias,"%s/b",dir)>0);
    assert(snprintf(independent,sizeof independent,"%s/c",dir)>0);
    int a=open(path,O_CREAT|O_EXCL|O_RDWR|O_CLOEXEC,0600);assert(a>=0);
    assert(write(a,sentinel,sizeof sentinel)==sizeof sentinel);
    assert(!link(path,alias));
    int b=open(alias,O_RDWR|O_CLOEXEC);assert(b>=0&&a!=b);
    int c=open(independent,O_CREAT|O_EXCL|O_RDWR|O_CLOEXEC,0600);assert(c>=0);
    assert(write(c,sentinel,sizeof sentinel)==sizeof sentinel);
    int same[]={a,b}; int different[]={a,c};
    assert(talkman_arc_output_fd_status(same,2,1,NULL)==13);
    assert(talkman_arc_output_fd_status(different,2,1,NULL)==0);
    /* Inode identity survives unlink and separate open descriptions. */
    assert(!unlink(path)&&!unlink(alias)&&!unlink(independent));
    assert(talkman_arc_output_fd_status(same,2,1,NULL)==13);
    assert(talkman_arc_output_fd_status(different,2,1,NULL)==0);
    intact(a);intact(b);intact(c);close(a);close(b);close(c);assert(!rmdir(dir));
    puts("real hardlink/reopen/unlink and distinct temp inodes PASS");
}
int main(void){check_memfd_shapes();check_reopened_inode();return 0;}
