"""Read_3a exact source safety on neutral temporary shared-file fixtures."""
from hashlib import sha1
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]
CAMERA=ROOT/('camera-clark' if (ROOT/'camera-family.mk').is_file() else 'camera')
ARC=CAMERA/'windows_arc'
SOURCE=ARC/'talkman_icarosd.c'
PINS={'673a0579c70b83570e5140f80ea7161fa0a8af5a',
      '32e6f949b439588a8d03ca09e1d9d3ccc3e8b10f',
      'b4d90f40abc8914017d3c33b91662a1bb23733f0'}
DELTA=' struct stat st;if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_size!=1024){close(fd);return 2;}\n'
OPEN=' int fd=open(TALKMAN_3A_LIVE_PATH,O_RDONLY|O_CLOEXEC);if(fd<0)return 1;\n'
MAP=' void *m=mmap(NULL,1024,PROT_READ,MAP_SHARED,fd,0);close(fd);if(m==MAP_FAILED)return 2;\n'

def blob(data):
    if isinstance(data,str):data=data.encode()
    return sha1(b'blob '+str(len(data)).encode()+b'\0'+data).hexdigest()

def prior_r02_slot_reader(source):
    if DELTA not in source:return source
    if source.count(DELTA)!=1 or OPEN+DELTA+MAP not in source:
        raise AssertionError('R02 size delta not at exact reviewed site')
    return source.replace(DELTA,'',1)

HARNESS=r'''
#define _GNU_SOURCE
#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "talkman_3a_live.h"
/* All files are under the neutral test's temporary directory. Never use
 * the production vendor path or actual 3A camera data. */
static const char *test_path;
#undef TALKMAN_3A_LIVE_PATH
#define TALKMAN_3A_LIVE_PATH test_path
%s
%s
int main(int argc,char **argv) {
  assert(argc==4);test_path=argv[1];const char *mode=argv[2];uint32_t camera=(uint32_t)atoi(argv[3]);
  struct rlimit zero={0,0};assert(!setrlimit(RLIMIT_CORE,&zero));
  if(!strcmp(mode,"valid") || !strcmp(mode,"odd") || !strcmp(mode,"stale") || !strcmp(mode,"future") || !strcmp(mode,"bad")) {
    int fd=open(test_path,O_RDWR|O_CREAT|O_TRUNC,0600);assert(fd>=0&&!ftruncate(fd,1024));
    struct talkman_3a_live l={.seq=2,.magic=TALKMAN_3A_LIVE_MAGIC,.version=1,.profile=camera,.frame=19+camera,.sequence=33,.gamma_valid=1,.time_us=now_us()};
    memset(l.compact,0x55,112);l.compact[112]=1;memset(l.gamma,0x6a,256);
    if(!strcmp(mode,"odd"))l.seq=3;
    if(!strcmp(mode,"stale"))l.time_us=0;
    if(!strcmp(mode,"future"))l.time_us+=6000000u;
    if(!strcmp(mode,"bad"))l.magic=0;
    assert(pwrite(fd,&l,sizeof l,512*camera)==(ssize_t)sizeof l);assert(!close(fd));
  }
  struct talkman_3a_live out={0};int result=read_3a(camera,&out);
  if(result==0){assert(out.magic==TALKMAN_3A_LIVE_MAGIC);assert(out.frame==19+camera);assert(out.profile==camera);assert(out.gamma[0]==0x6a);assert(out.compact[112]==1);}
  printf("status=%%d\n",result);return result;
}
'''

class R02SlotSize(unittest.TestCase):
    def test_exact_delta(self):
        s=SOURCE.read_text()
        self.assertIn('#include <sys/stat.h>',s)
        self.assertEqual(s.count(DELTA),1)
        self.assertIn(OPEN+DELTA+MAP,s)
        # Invert only the exact independently reviewed FD guards before prior pinned fixture.
        pre_fd=s
        fd_pairs=(('   }else if(hw_req){\n    struct talkman_hwjpeg_params hp;struct stat observed[4],so;uint64_t t0=now_ms();\n    r.version=TALKMAN_HWJPEG_VERSION;\n    memset(&hp,0,sizeof hp);\n    const int fd_status=talkman_arc_output_fd_status(fds,nfd,1,observed);\n    /* The original NV12/parameters must survive failure for the app\'s\n     * software fallback. Never truncate an aliased or unknown output. */\n    int safe_output=fd_status==0;\n    if(fd_status)r.status=fd_status==13?13:11;\n    else if(observed[2].st_size!=(off_t)sizeof hp||\n       pread(fds[2],&hp,sizeof hp,0)!=(ssize_t)sizeof hp)r.status=11;\n    else if(hwj_check_params(&hp,(uint64_t)observed[0].st_size))r.status=12;\n    else{\n     uint64_t jpeg_start=prop_on(ARC_DIAG_PROP)?now_us():0;\n     r.status=run_hwjpeg(fds[0],fds[1],fds[2],&r.elapsed_ms);\n     if(jpeg_start)LOG("RE16_ARC_TIME seq=%u jpeg_us=%llu status=%u",q.sequence,\n         (unsigned long long)(now_us()-jpeg_start),r.status);\n     if(!r.status){\n      if(fstat(fds[1],&so)){r.status=14;safe_output=0;}\n      else if(so.st_size<4||so.st_size>(off_t)((uint64_t)hp.dst_w*hp.dst_h*3/2+65536))r.status=14;\n     }\n     if(!r.status){r.output_bytes=(uint32_t)so.st_size;r.width=hp.dst_w;r.height=hp.dst_h;}\n    }\n    if(r.status&&safe_output)ftruncate(fds[1],0);\n    LOG("RE16_HWJPEG seq=%u status=%u win=%ux%u dst=%ux%u q=%u bytes=%u ms=%u service_ms=%u peer=%u",q.sequence,r.status,hp.win_w,hp.win_h,hp.dst_w,hp.dst_h,hp.quality,\n        r.output_bytes,r.elapsed_ms,(unsigned)(now_ms()-t0),peer.uid);\n', '   }else if(hw_req){\n    struct talkman_hwjpeg_params hp;struct stat sn,sp,so;uint64_t t0=now_ms();\n    r.version=TALKMAN_HWJPEG_VERSION;\n    memset(&hp,0,sizeof hp);\n    if(fstat(fds[0],&sn)||fstat(fds[2],&sp)||fstat(fds[1],&so)||sp.st_size!=(off_t)sizeof hp||\n       pread(fds[2],&hp,sizeof hp,0)!=(ssize_t)sizeof hp)r.status=11;\n    else if(hwj_check_params(&hp,(uint64_t)sn.st_size))r.status=12;\n    else if(fds[0]==fds[1]||(sn.st_dev==so.st_dev&&sn.st_ino==so.st_ino))r.status=13;\n    else{\n     uint64_t jpeg_start=prop_on(ARC_DIAG_PROP)?now_us():0;\n     r.status=run_hwjpeg(fds[0],fds[1],fds[2],&r.elapsed_ms);\n     if(jpeg_start)LOG("RE16_ARC_TIME seq=%u jpeg_us=%llu status=%u",q.sequence,\n         (unsigned long long)(now_us()-jpeg_start),r.status);\n     if(!r.status&&(fstat(fds[1],&so)||so.st_size<4||so.st_size>(off_t)((uint64_t)hp.dst_w*hp.dst_h*3/2+65536)))r.status=14;\n     if(!r.status){r.output_bytes=(uint32_t)so.st_size;r.width=hp.dst_w;r.height=hp.dst_h;}\n    }\n    if(r.status)ftruncate(fds[1],0);\n    LOG("RE16_HWJPEG seq=%u status=%u win=%ux%u dst=%ux%u q=%u bytes=%u ms=%u service_ms=%u peer=%u",q.sequence,r.status,hp.win_w,hp.win_h,hp.dst_w,hp.dst_h,hp.quality,\n        r.output_bytes,r.elapsed_ms,(unsigned)(now_ms()-t0),peer.uid);\n'), ('   }else if(dng_req&&(output_status=talkman_arc_output_fd_status(fds,nfd,1,NULL))){\n    r.status=output_status;\n    LOG("ARC_DNG seq=%u camera=%u status=%u reason=output-fd-identity peer=%u",q.sequence,camera,r.status,peer.uid);\n   }else if(dng_req){', '   }else if(dng_req){'), ('   }else if(valid&&(output_status=talkman_arc_output_fd_status(fds,nfd,count,NULL))){\n    r.status=output_status;\n    LOG("ARC_REQUEST seq=%u camera=%u frames=%u status=%u reason=output-fd-identity peer=%u",q.sequence,camera,count,r.status,peer.uid);\n   }else if(valid){', '   }else if(valid){'), ('#include "talkman_arc_protocol.h"\n#include "talkman_arc_fd.h"\n', '#include "talkman_arc_protocol.h"\n'), ('   int output_status=0;\n', ''))
        for new,prior in fd_pairs:
            self.assertEqual(pre_fd.count(new),1)
            pre_fd=pre_fd.replace(new,prior,1)
        self.assertEqual(blob(pre_fd),'8c12004c96a5f3e9c785a6b98e5bf4cb5c5f29b9')
        old=prior_r02_slot_reader(pre_fd)
        if blob(old) not in PINS:
            guard='   }else if(valid&&llf&&access(LLF_EXE,X_OK)){\n    /* The optional owner-built LLF worker is unavailable. Keep the existing\n     * exec failure status, but do not modify packet gains or truncate output. */\n    r.status=100u+127u;\n    LOG("ARC_REQUEST seq=%u camera=%u pipe=LowLightFusion frames=%u status=%u reason=renderer-unavailable errno=%d peer=%u",\n        q.sequence,camera,count,r.status,errno,peer.uid);\n'
            anchor='   }else if(valid){\n    int trace=fast_mode()!=ARCFAST_OFF;'
            self.assertEqual(old.count(guard+anchor),1)
            old=old.replace(guard+anchor,anchor,1)
        self.assertIn(blob(old),PINS)
        self.assertEqual(blob((ARC/'talkman_3a_live.h').read_bytes()),'17eb5cafb814195ad017b0953ee034e6abc543ac')
    def test_actual_temp_file_guard(self):
        s=SOURCE.read_text()
        now=s[s.index('static uint64_t now_us(void)'):s.index('/* Latest really forwarded original AWB result',s.index('static uint64_t now_us(void)'))]
        reader=s[s.index('static int read_3a('):s.index('static int mfd_with(')]
        with tempfile.TemporaryDirectory() as td:
            work=Path(td);src=work/'slot.c';exe=work/'slot';src.write_text(HARNESS%(now,reader))
            subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-O2','-I'+str(ARC),str(src),'-o',str(exe)],check=True)
            empty=work/'empty';empty.touch();short=work/'short';short.write_bytes(b'\x00'*511)
            large=work/'large';large.write_bytes(b'\x00'*1025);directory=work/'directory';directory.mkdir()
            cases=[(empty,'empty',0,2),(short,'short',1,2),(large,'large',0,2),(directory,'directory',0,2),(work/'absent','absent',0,1)]
            for camera in (0,1):
                for mode,want in [('valid',0),('odd',3),('bad',4),('stale',5),('future',5)]:
                    cases.append((work/f'{mode}-{camera}',mode,camera,want))
            for p,mode,camera,want in cases:
                with self.subTest(mode=mode,camera=camera):
                    run=subprocess.run([str(exe),str(p),mode,str(camera)],capture_output=True,text=True)
                    self.assertEqual(run.returncode,want,f'Status {run.returncode}: {run.stdout} {run.stderr}')
                    self.assertIn(f'status={want}',run.stdout)
            print(f'actual R02 reader {len(cases)} neutral temp-file checks')
    def test_existing_fallback_and_seqlock(self):
        s=SOURCE.read_text();r=s[s.index('static int read_3a('):s.index('static int mfd_with(')]
        self.assertIn('if(a&1){usleep(200);continue;}',r)
        self.assertIn('if(__atomic_load_n(&l->seq,__ATOMIC_RELAXED)==a)rc=0;',r)
        self.assertIn('if(rc)return rc;',r)
        self.assertIn('if(n<out->time_us||n-out->time_us>5000000u)return 5;',r)
        self.assertIn('int r3=read_3a(camera,&l);',s)
        self.assertIn('if(!r3&&l.gamma_valid)',s)
if __name__=='__main__':unittest.main(verbosity=2)
