#!/usr/bin/env python3
"""Original-color per-request decline versus transport failure (neutral)."""
from hashlib import sha1
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
LSC = ROOT/'camera-clark/windows_lsc'
if not (LSC/'lsc_client.c').is_file():
    LSC = ROOT/'camera/windows_lsc'
SOURCE = LSC/'lsc_client.c'
OLD = '  if(header[0]!=magic||header[1]!=sequence||header[2])goto failed;\n'
NEW = ('  if(header[0]!=magic||header[1]!=sequence)goto failed;\n'
       '  if(header[2]){\n'
       '   /* A complete original-color input rejection is not a broken socket.\n'
       '    * Keep the existing response fallback eligible; never accept this result. */\n'
       '   if((magic==COLOR_ORIGINAL_VIEW_MAGIC||magic==COLOR_ORIGINAL_STILL_MAGIC)&&\n'
       '      header[2]>=3&&header[2]<=7){retry_after=0;goto done;}\n'
       '   goto failed;\n'
       '  }\n')
POST_TO_PRE = {
    '014db6f84d445639e51b81cd509b3f7067d44e42':'274c65811427aa5c1b5453f575d21f9d40fc0c05',
    'e406a0b6548d6b75dcc4dc7c09ef7f6f31dbe679':'a178d653f1d0c229b537fa2de239ccf56699e661',
}


def blob(data):
    if isinstance(data,str): data=data.encode()
    return sha1(b'blob '+str(len(data)).encode()+b'\0'+data).hexdigest()


def prior_blc_client(source):
    """Only exact reviewed postimages may project to their exact BLC preimages."""
    pin=POST_TO_PRE.get(blob(source))
    if pin is None:
        return source
    old,new=(OLD.encode(),NEW.encode()) if isinstance(source,bytes) else (OLD,NEW)
    if source.count(new)!=1:
        raise AssertionError('missing exact color-decline delta')
    inverse=source.replace(new,old,1)
    if blob(inverse)!=pin:
        raise AssertionError('color-decline inverse does not restore prior BLC client')
    return inverse


def response_dispatch(source):
    block = source.split('static int exchange_size(',1)[1].split('static int exchange(',1)[0]
    dispatch = block.split('  uint32_t *header=output;\n',1)[1].split('\n }\nfailed:',1)[0]
    return block,dispatch


HARNESS = r'''
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include "lsc_protocol.h"
struct result { int status, cached; time_t retry; };
/* Real post-receive header branch; failure bookkeeping is scalar, never IPC. */
static struct result actual(uint32_t magic,uint32_t sequence,const uint32_t *header,int complete_frame) {
 int status=-1,descriptor=9; time_t retry_after=0; struct timespec now={.tv_sec=100};
 if(!complete_frame)goto failed; /* The real exact-byte gate precedes the dispatcher. */
ACTUAL_DISPATCH
failed:
 descriptor=-1;retry_after=now.tv_sec+5;
done:
 return (struct result){status,descriptor>=0,retry_after};
}
int main(void) {
 const uint32_t kinds[]={COLOR_ORIGINAL_VIEW_MAGIC,COLOR_ORIGINAL_STILL_MAGIC,
    COLOR_VIEW_MAGIC,COLOR_STILL_MAGIC,COLOR_SRGB_VIEW_MAGIC,COLOR_SRGB_STILL_MAGIC,
    LINEAR_MAGIC,LSC_MAGIC,LSC_META_MAGIC,LSC_ORIGINAL_CCT_MAGIC,LSC_ORIGINAL_CCT_META_MAGIC,
    LSC_ORIGINAL_CCT_LUX_MAGIC,LSC_ORIGINAL_CCT_LUX_META_MAGIC,LSC_TEMPORAL_MAGIC,
    LSC_TEMPORAL_META_MAGIC,0,UINT32_MAX};
 unsigned n=0,bad=0;
 for(unsigned m=0;m<sizeof(kinds)/sizeof(*kinds);++m)
   for(unsigned i=0;i<257;++i)
     for(unsigned ok_magic=0;ok_magic<2;++ok_magic)
       for(unsigned ok_seq=0;ok_seq<2;++ok_seq)
         for(unsigned framed=0;framed<2;++framed){
           uint32_t worker_status=i==256?UINT32_MAX:i;
           uint32_t header[]={kinds[m]^(ok_magic?0u:1u),15u+(ok_seq?0u:1u),worker_status};
           int match=framed&&ok_magic&&ok_seq;
           int success=match&&worker_status==0;
           int declined=match&&m<2&&i>=3&&i<=7;
           struct result got=actual(kinds[m],15,header,framed);
           int cached=success||declined;
           /* A decline must still return -1; cached peer allows the existing fallback. */
           if(got.status!=(success?0:-1)||got.cached!=cached||got.retry!=(cached?0:105)){
             if(bad<8)fprintf(stderr,"magic=%08x status=%u framed=%u match=%u,%u got=%d/%d/%ld\n",
                 kinds[m],worker_status,framed,ok_magic,ok_seq,got.status,got.cached,(long)got.retry);
             ++bad;
           }
           ++n;
         }
 printf("Original-color decline dispatcher: %u neutral cases, failures=%u\n",n,bad);
 return bad?1:0;
}
'''


class ColorOriginalDecline(unittest.TestCase):
    def test_exact_delta(self):
        src=SOURCE.read_text()
        self.assertEqual(src.count(NEW),1)
        self.assertIn(blob(src),POST_TO_PRE)
        inverse=prior_blc_client(src)
        self.assertEqual(blob(inverse),POST_TO_PRE[blob(src)])
        self.assertEqual(inverse.count(OLD),1)
        self.assertEqual(inverse.replace(OLD,NEW,1),src)

    def test_real_dispatch(self):
        block,dispatch=response_dispatch(SOURCE.read_text())
        # The scalar harness models only the precondition of successful exact-byte reception.
        self.assertLess(block.index('recv(descriptor,output,bytes,MSG_TRUNC)!=(ssize_t)bytes)'),
                        block.index('uint32_t *header=output;'))
        self.assertIn('if(!cached&&now.tv_sec<retry_after)goto done;',block)
        self.assertIn('descriptor=-1;retry_after=now.tv_sec+5;',block)
        self.assertIn('descriptors[slot]=descriptor;retries[slot]=retry_after;',block)
        with tempfile.TemporaryDirectory(prefix='talkman-color-decline-') as name:
            src=Path(name)/'scalar.c'; exe=Path(name)/'scalar'
            src.write_text(HARNESS.replace('ACTUAL_DISPATCH',dispatch))
            subprocess.run(['gcc','-std=c11','-O2','-Wall','-Wextra','-Werror','-fsanitize=undefined',
                            '-I',str(LSC),str(src),'-o',str(exe)],check=True)
            result=subprocess.run([str(exe)],capture_output=True,text=True)
            print(result.stdout.strip())
            self.assertEqual(result.returncode,0,result.stderr)

    def test_actual_client_compiles_only(self):
        self.assertEqual(blob((LSC/'lsc_protocol.h').read_bytes()),'54f7a700226c58e232722052d2c364e4bb09bcac')
        self.assertEqual(blob((LSC/'lsc_client.h').read_bytes()),'437626020d3c3dbfbf6f64606d22a1d4965e5808')
        with tempfile.TemporaryDirectory(prefix='talkman-color-decline-object-') as name:
            output=Path(name)/'lsc_client.o'
            subprocess.run(['gcc','-std=gnu11','-Os','-Wall','-Wextra','-Werror','-fvisibility=hidden','-c',str(SOURCE),'-o',str(output)],check=True)
            self.assertEqual(output.read_bytes()[:4],b'\x7fELF')


if __name__=='__main__':
    unittest.main()
