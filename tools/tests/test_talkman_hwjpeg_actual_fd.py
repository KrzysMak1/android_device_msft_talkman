"""Actual extracted v8 branch on neutral memfds.
No actual Image/NV12, encoder, daemon, or vendor worker used."""
from pathlib import Path
import tempfile,subprocess,unittest
ROOT=Path(__file__).resolve().parents[2]
ARC=ROOT/'camera/windows_arc'
S=(ARC/'talkman_icarosd.c').read_text()
H=S.split('}else if(hw_req){',1)[1].split('}else if(valid&&llf&&access(LLF_EXE,X_OK)){',1)[0]
C=r'''
#define _GNU_SOURCE
#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
static int fault,called,late_fd;
static int neutral_stat(int fd,struct stat *s){if(fault==3&&called&&fd==late_fd){errno=EIO;return -1;}return fstat(fd,s);}
#define fstat neutral_stat
HELPER
#define TALKMAN_HWJPEG_VERSION 8
#define ARC_DIAG_PROP "neutral"
#define LOG(...) do { if(0)fprintf(stderr,__VA_ARGS__); }while(0)
struct talkman_hwjpeg_params {unsigned win_w,win_h,dst_w,dst_h,quality;};
struct reply{uint32_t version,status,output_bytes,width,height,elapsed_ms;};
static uint64_t now_ms(void){return 1;}static uint64_t now_us(void){return 1;}static int prop_on(const char*p){(void)p;return 0;}
static int hwj_check_params(const struct talkman_hwjpeg_params*p,uint64_t n){(void)p;(void)n;return fault==1;}
static unsigned run_hwjpeg(int in,int out,int params,uint32_t*elapsed){
 (void)in;(void)params;(void)elapsed;called++;if(fault==2)return 22;
 assert(!ftruncate(out,0));assert(pwrite(out,"TEST",4,0)==4);
 return 0;
}
static struct reply run(int *fds){
 const unsigned nfd=3;struct reply r={0};struct {unsigned sequence;}q={0};struct{unsigned uid;}peer={0};called=0;late_fd=fds[1];
 (void)nfd;
 BRANCH
 return r;
}
static int make(const void*p,size_t n){int f=memfd_create("neutral",MFD_CLOEXEC);assert(f>=0);assert(write(f,p,n)==(ssize_t)n);return f;}
static void intact(int f,const void*p,size_t n){struct stat s;char b[128];assert(n<=sizeof b);assert(!fstat(f,&s)&&s.st_size==(off_t)n);assert(pread(f,b,n,0)==(ssize_t)n&&!memcmp(b,p,n));}
int main(void){
 static const char a[]="neutral sentinel";
 struct talkman_hwjpeg_params hp={1,1,1,1,90};
 int in=make(a,sizeof a),out=make(a,sizeof a),params=make(&hp,sizeof hp);
 int alias[]={in,dup(in),params};assert(alias[1]>=0);
 struct reply r=run(alias);assert(r.status==13);intact(in,a,sizeof a);assert(called==0);close(alias[1]);
 int pa[]={in,dup(params),params};r=run(pa);assert(r.status==13);intact(params,&hp,sizeof hp);assert(called==0);close(pa[1]);
 int unknown[]={-1,out,params};r=run(unknown);assert(r.status==11);intact(out,a,sizeof a);
 int normal[]={in,out,params};fault=1;r=run(normal);assert(r.status==12);struct stat st;assert(!fstat(out,&st)&&!st.st_size);assert(pwrite(out,a,sizeof a,0)==sizeof a);
 fault=2;r=run(normal);assert(r.status==22);assert(!fstat(out,&st)&&!st.st_size);
 fault=3;r=run(normal);assert(r.status==14);fault=0;intact(out,"TEST",4);
 r=run(normal);assert(r.status==0&&r.output_bytes==4);intact(out,"TEST",4);intact(in,a,sizeof a);intact(params,&hp,sizeof hp);
 close(in);close(out);close(params);puts("Actual v8 FD neutral 7 cases");return 0;
}
'''
class TestActualHWJPEG(unittest.TestCase):
 def test_real_helper_memfd_inode(self):
  with tempfile.TemporaryDirectory() as d:
   exe=Path(d)/'arcfd'
   subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror',str(ARC/'tests/test_arc_output_fd.c'),'-o',str(exe)],check=True)
   subprocess.run([str(exe)],check=True)
 def test_source_guards(self):
  guard='}else if(valid&&(output_status=talkman_arc_output_fd_status(fds,nfd,count,NULL))){'
  llf='}else if(valid&&llf&&access(LLF_EXE,X_OK)){'
  self.assertLess(S.index(llf),S.index(guard))
  self.assertLess(S.index(guard),S.index('check=check_packet(fds[k],camera,q.packet_bytes',S.index(guard)))
  dg='}else if(dng_req&&(output_status=talkman_arc_output_fd_status(fds,nfd,1,NULL))){'
  self.assertLess(S.index(dg),S.index('check=check_packet(fds[0],camera,q.packet_bytes',S.index(dg)))
  self.assertIn('if(r.status&&safe_output)ftruncate(fds[1],0);',H)
  self.assertEqual(H.count('ftruncate('),1)
 def test_actual_branch(self):
  with tempfile.TemporaryDirectory() as d:
   d=Path(d);p=d/'t.c';helper='#include "talkman_arc_fd.h"' if (ARC/'talkman_arc_fd.h').exists() else ''
   p.write_text(C.replace('HELPER',helper).replace('BRANCH',H))
   subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-I'+str(ARC),str(p),'-o',str(d/'t')],check=True)
   subprocess.run([str(d/'t')],check=True)
if __name__=='__main__':unittest.main()
