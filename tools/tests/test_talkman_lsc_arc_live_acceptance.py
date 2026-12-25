#!/usr/bin/env python3
"""Exercise the real LSC metadata/live publication decisions with neutral values."""
import pathlib
import subprocess
import tempfile
import unittest
from test_talkman_lsc_awb_register import prior_lsc_awb_register
from test_talkman_front_lsc_total_gain import prior_front_lsc_gain
from hashlib import sha1

ROOT=pathlib.Path(__file__).resolve().parents[2]
FAMILY=ROOT/'camera-clark'
if not (FAMILY/'windows_lsc/lsc_isp_bridge.c').is_file():
    FAMILY=ROOT/'camera'
BRIDGE=(FAMILY/'windows_lsc/lsc_isp_bridge.c').read_text()
HEADER=(FAMILY/'windows_arc/talkman_arc_win1to1.h').read_text()
ARC=(FAMILY/'windows_arc/talkman_icarosd.c').read_text()
OLD_META='if(s&&s->private_state==private_state&&s->temporal_stream==snapshot.temporal_stream)'
NEW_META='const int accepted=s&&s->private_state==private_state&&s->temporal_stream==snapshot.temporal_stream;\n if(accepted)'
OLD_ARC='if(prop(ARC_WIN1TO1_PROP))'
NEW_ARC='if(accepted&&prop(ARC_WIN1TO1_PROP))'

def blob(data):
    data=data.encode()
    return sha1(b'blob '+str(len(data)).encode()+b'\0'+data).hexdigest()

def extract(marker,source):
    start=source.index(marker)
    brace=source.index('{',start)
    pos=brace+1
    depth=1
    while depth:
        depth+=(source[pos]=='{')-(source[pos]=='}')
        pos+=1
    return source[start:pos]

HARNESS=r'''
#include <stdint.h>
#include <stdio.h>
#include <assert.h>
#include <stddef.h>
struct neutral_state {const void *private_state; uint64_t temporal_stream;};
static int property_on;
static int prop(const char *key) {(void)key;return property_on;}
#define ARC_WIN1TO1_PROP "neutral"
static unsigned decide(const struct neutral_state *s, const void *private_state,
                       struct neutral_state snapshot) {
 unsigned out=0;
ACTUAL_META {out|=1;}
ACTUAL_ARC {out|=2;}
 return out;
}
int main(void){
 int a,b;
 unsigned count=0, failed=0;
 const uint64_t streams[]={0,1,2,UINT64_MAX};
 const void *pointers[]={NULL,&a,&b};
 for(unsigned present=0;present<2;++present)
  for(unsigned p=0;p<3;++p)
   for(unsigned q=0;q<3;++q)
    for(unsigned i=0;i<4;++i)
     for(unsigned j=0;j<4;++j)
      for(property_on=0;property_on<2;++property_on){
       struct neutral_state state={pointers[p],streams[i]},snapshot={NULL,streams[j]};
       unsigned actual=decide(present?&state:NULL,pointers[q],snapshot);
       const unsigned expected=(present&&p==q&&i==j)?(property_on?3:1):0;
       ++count;
       if(actual!=expected)++failed;
      }
 printf("Actual acceptance cases: %u, failures=%u\n",count,failed);
 return failed?1:0;
}
'''

class LiveAcceptance(unittest.TestCase):
    def test_existing_metadata_gate_controls_live_publish(self):
        pack=extract('void talkman_lsc_pack(',BRIDGE)
        self.assertIn(NEW_META,pack)
        self.assertIn(NEW_ARC,pack)
        self.assertLess(pack.index('original(hardware,command);'),pack.index(NEW_META))
        self.assertLess(pack.index(NEW_META),pack.index('pthread_mutex_unlock(&guard);',pack.index(NEW_META)))
        self.assertLess(pack.index('pthread_mutex_unlock(&guard);',pack.index(NEW_META)),pack.index(NEW_ARC))
        self.assertIn('rec.time_us=monotonic_us();',pack)
        # Reconstruct the exact preimage only to prove all remaining source unchanged.
        self.assertEqual(BRIDGE.count(NEW_META),1)
        self.assertEqual(BRIDGE.count(NEW_ARC),1)
        self.assertEqual(blob(prior_front_lsc_gain(prior_lsc_awb_register(BRIDGE)).replace(NEW_META,OLD_META,1).replace(NEW_ARC,OLD_ARC,1)),
                         '5d5043532bcac7715ba388834198c9d85bc6327f')
    def test_actual_consumer_uses_age_not_context(self):
        valid=extract('static inline int talkman_win_lsc_live_valid(',HEADER)
        self.assertIn('rec->camera != camera',valid)
        self.assertIn('rec->checksum != talkman_win_lsc_live_checksum(rec)',valid)
        self.assertIn('now_us - rec->time_us > max_age_us',valid)
        self.assertNotIn('rec->frame',valid)
        self.assertNotIn('temporal_stream',valid)
        self.assertIn('ARC_WIN_LSC_MAX_AGE_US  = 2000000u',HEADER)
        read=extract('static int arc_live_windows_lsc_fd(',ARC)
        self.assertIn('now_us(),ARC_WIN_LSC_MAX_AGE_US,&live',read)
        self.assertIn('talkman_win_lsc_live_pack(camera,live.gains,packed);',read)
        self.assertIn('if(!history&&win1to1&&talkman_arc_lsc_geometry(camera,w,h))',ARC)
    def test_real_predicates_on_neutral_records(self):
        # The harness executes only the actual two C conditions; no worker,
        # rendering, file I/O, native pack or fabricated camera device.
        pack=extract('void talkman_lsc_pack(',BRIDGE)
        meta=NEW_META if NEW_META in pack else OLD_META
        arc=NEW_ARC if NEW_ARC in pack else OLD_ARC
        self.assertIn(meta,pack)
        self.assertIn(arc,pack)
        code=HARNESS.replace('ACTUAL_META',meta).replace('ACTUAL_ARC',arc)
        with tempfile.TemporaryDirectory() as td:
            src=pathlib.Path(td)/'test.c'
            out=pathlib.Path(td)/'test'
            src.write_text(code)
            subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror',str(src),'-o',str(out)],check=True)
            result=subprocess.run([str(out)],text=True,capture_output=True)
            print(result.stdout.strip())
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)

if __name__=='__main__':
    unittest.main()
