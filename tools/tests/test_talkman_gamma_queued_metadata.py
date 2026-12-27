#!/usr/bin/env python3
"""Exercise real queue result/metadata predicates using neutral scalar state."""
from hashlib import sha1
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]
GAMMA=ROOT/'camera-clark/windows_gamma'
if not (GAMMA/'windows_gamma_bridge.c').is_file():
    GAMMA=ROOT/'camera/windows_gamma'
SOURCE=(GAMMA/'windows_gamma_bridge.c').read_text()
OLD='  else if(replace)s->needs_restore=1;\n'
NEW='  else {s->queued=0;if(replace)s->needs_restore=1;}\n'
PINS={'a6ab529aaead94e0b46a824ce508d80a0dc2d7e4','a1eb9cbc1e8c82b26e0ca9e63c440938a21f9e1f'}

def blob(data):
    data=data.encode()
    return sha1(b'blob '+str(len(data)).encode()+b'\0'+data).hexdigest()

# Matched tone index (re16.toneidx=2): the only other edits since the pinned file.
TONE=(('#include "../windows_aec/tone_diag_gate.h"\n','',1),
      ('uint64_t talkman_tone_components(unsigned profile){','static uint64_t gamma_components(unsigned profile){',1),
      ('talkman_tone_components(','gamma_components(',3),
      (''' /* NOT 1:1 with Windows. In matched mode leave the native queue alone
  * instead of selecting a Windows curve with Clark's exposure index. */
 return tone_re16_mode()==2?-1:owner->aec.index;
''',' return owner->aec.index;\n',1))

def prior_queue_bridge(source):
    if TONE[0][0] in source:
        for new,old,count in TONE:
            if source.count(new)!=count:
                raise AssertionError('tone delta outside exact sites')
            source=source.replace(new,old)
    if NEW not in source:
        return source
    queue=extract('int talkman_gamma_queue(',source)
    if source.count(NEW)!=1 or queue.count(NEW)!=1:
        raise AssertionError('queue failure delta outside exact site')
    return source.replace(NEW,OLD,1)

def extract(marker,source):
    a=source.index(marker)
    brace=source.index('{',a)
    b=brace+1
    depth=1
    while depth:
        depth+=(source[b]=='{')-(source[b]=='}')
        b+=1
    return source[a:b]

HARNESS=r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>

typedef struct gamma_state {
 void *private_state; uint32_t fingerprint,last_frame;
 int queued,overridden,needs_restore,last_index;unsigned reports;
} gamma_state;
static unsigned char physical[0x2080], other[0x2080];
PROFILE
static unsigned actual_result(gamma_state *s, void *private, int result, int replace){
 struct {uint32_t frame;} q={71};
 int index=19;
 unsigned report=0;
QUEUE
 return report;
}
static int actual_metadata(gamma_state owner,const uint8_t *private) {
METADATA
 return 1;
}
static unsigned total,fail;
static void check(int yes){++total;if(!yes)++fail;}
int main(void){
 const uint32_t profiles[]={0,0x352a339e,0xcb872a85};
 for(unsigned present=0;present<2;++present)
  for(unsigned match=0;match<2;++match)
   for(unsigned q=0;q<2;++q)
    for(unsigned o=0;o<2;++o)
     for(unsigned restore=0;restore<2;++restore)
      for(unsigned result=0;result<2;++result)
       for(unsigned replace=0;replace<2;++replace)
        for(unsigned profile=0;profile<3;++profile)
         for(unsigned eq=0;eq<2;++eq) {
          gamma_state state={physical,profiles[profile],7,(int)q,(int)o,(int)restore,3,13};
          gamma_state expected=state;
          unsigned expected_report=0;
          const int accepted=present&&match;
          if(accepted){
           if(result){
            expected.queued=1;expected.overridden=replace;expected.needs_restore=0;
            if(replace){expected.last_frame=71;expected.last_index=19;expected_report=expected.reports++;}
           }else{
            expected.queued=0;
            if(replace)expected.needs_restore=1;
           }
          }
          memset(physical,0,sizeof(physical));
          if(!eq)physical[0x1480]=1;
          unsigned report=actual_result(present?&state:NULL,match?physical:other,result,replace);
          check(report==expected_report);
          check(state.queued==expected.queued);
          check(state.overridden==expected.overridden);
          check(state.needs_restore==expected.needs_restore);
          check(state.last_frame==expected.last_frame);
          check(state.last_index==expected.last_index);
          check(state.reports==expected.reports);
          check(state.private_state==expected.private_state&&state.fingerprint==expected.fingerprint);
          check(actual_metadata(state,physical)==(expected.queued&&profile&&eq));
          check(actual_metadata(state,other)==0);
         }
 for(int replacement=0;replacement<2;++replacement) {
  memset(physical,0,sizeof physical);
  gamma_state s={physical,0x352a339e,0,0,0,0,0,0};
  actual_result(&s,physical,1,replacement);check(actual_metadata(s,physical));
  actual_result(&s,physical,0,replacement);check(!actual_metadata(s,physical));
  actual_result(&s,other,1,replacement);check(!actual_metadata(s,physical));
  actual_result(&s,physical,1,replacement);check(actual_metadata(s,physical));
 }
 printf("Actual queued gamma eligibility checks: %u, failures=%u\n",total,fail);
 return fail?1:0;
}
'''

class QueueMetadata(unittest.TestCase):
    def test_exact_failure_delta_only(self):
        queue=extract('int talkman_gamma_queue(',SOURCE)
        self.assertIn(NEW,queue)
        self.assertNotIn(OLD,queue)
        self.assertIn('if(!result&&replace){memcpy((uint8_t *)private+0x880,old,3072);memcpy((uint8_t *)private+0x2080,old+3072,1536);}',queue)
        self.assertIn('if(result){s->queued=1;s->overridden=replace;s->needs_restore=0;',queue)
        self.assertIn(blob(prior_queue_bridge(SOURCE)),PINS)
    def test_existing_metadata_trigger_and_native_guard_untouched(self):
        meta=extract('static void gamma_queued_metadata(',SOURCE)
        self.assertIn('if(!meta||gamma_word(meta,0x57dc)||!gamma_word(context,0x50))return;',meta)
        self.assertIn('if(!owner.queued||owner.private_state!=private||gamma_profile(owner.fingerprint)<0||',meta)
        self.assertIn('memcmp(private+0x880,private+0x1480,3072))return;',meta)
        trig=extract('int talkman_gamma_trigger(',SOURCE)
        self.assertIn('if(result&&context&&event){pthread_mutex_lock((void *)((uint8_t *)context+0x10));gamma_queued_metadata(context,event);pthread_mutex_unlock((void *)((uint8_t *)context+0x10));}',trig)
    def test_real_queue_and_metadata_scalar_order(self):
        queue=extract('int talkman_gamma_queue(',SOURCE)
        state=extract('if(s&&s->private_state==private)',queue)
        profile=extract('static int gamma_profile(',SOURCE)
        meta=extract('static void gamma_queued_metadata(',SOURCE)
        start=meta.index(' if(!owner.queued')
        end=meta.index('return;',start)+len('return;')
        metadata=meta[start:end].replace('return;','return 0;')
        code=HARNESS.replace('PROFILE',profile).replace('QUEUE',state).replace('METADATA',metadata)
        with tempfile.TemporaryDirectory() as td:
            src=Path(td)/'test.c';exe=Path(td)/'test'
            src.write_text(code)
            subprocess.run(['cc','-std=c11','-O1','-Wall','-Wextra','-Werror',
                            '-Wno-misleading-indentation',str(src),'-o',str(exe)],check=True)
            result=subprocess.run([str(exe)],capture_output=True,text=True)
            print(result.stdout.strip())
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)

if __name__=='__main__':
    unittest.main()
