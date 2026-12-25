"""Neutral LSC AWB registration lifetime predicate, no native event execution."""
from hashlib import sha1
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
CAMERA=ROOT/('camera-clark' if (ROOT/'camera-family.mk').is_file() else 'camera')
SOURCE=CAMERA/'windows_lsc/lsc_isp_bridge.c'
PINS={'5d5043532bcac7715ba388834198c9d85bc6327f','9556b7f557f1789da9ced00ca948d5bf19982dab'}
OLD_SAMPLE='  pthread_mutex_lock(&guard);struct state *s=find_context(ctx);uint32_t fp=s?s->fingerprint:0;pthread_mutex_unlock(&guard);'
NEW_SAMPLE='  pthread_mutex_lock(&guard);struct state *s=find_context(ctx);uint32_t fp=s?s->fingerprint:0;uint64_t stream=s?s->temporal_stream:0;pthread_mutex_unlock(&guard);'
OLD_GATE='  if(s){if(valid){memcpy(s->awb_gains,gains,sizeof(gains));'
NEW_GATE='  if(s&&stream&&s->temporal_stream==stream){if(valid){memcpy(s->awb_gains,gains,sizeof(gains));'

def blob(data):
    if isinstance(data,str):data=data.encode()
    return sha1(b'blob '+str(len(data)).encode()+b'\0'+data).hexdigest()

def prior_lsc_awb_register(source):
    if NEW_SAMPLE not in source:return source
    if source.count(NEW_SAMPLE)!=1 or source.count(NEW_GATE)!=1:
        raise AssertionError('LSC AWB registration delta not at exact reviewed site')
    return source.replace(NEW_SAMPLE,OLD_SAMPLE,1).replace(NEW_GATE,OLD_GATE,1)

HARNESS=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
struct state {uint64_t temporal_stream;};
static int actual(struct state *before,struct state *after){
 struct state *s=before;
 %s
 s=after;
 %s{return 1;}
 return 0;
}
int main(void){
  uint64_t ids[]={0,1,2,17,UINT64_MAX};unsigned cases=0;
  struct state prior={1},new_registration={2};
  if(actual(&prior,&new_registration)){fprintf(stderr,"old registration 1 wrongly accepted into new registration 2\n");return 1;}++cases;
  if(actual(NULL,&new_registration)){fprintf(stderr,"initially absent slot wrongly accepted into new registration 2\n");return 1;}++cases;
  for(unsigned a=0;a<2;a++)for(unsigned b=0;b<2;b++)
   for(unsigned i=0;i<5;i++)for(unsigned j=0;j<5;j++){
    struct state before={ids[i]},after={ids[j]};
    int got=actual(a?&before:NULL,b?&after:NULL),want=a&&b&&ids[i]&&ids[i]==ids[j];
    ++cases;if(got!=want){fprintf(stderr,"before=%%u/%%llu after=%%u/%%llu wanted=%%d actual=%%d\n",a,(unsigned long long)ids[i],b,(unsigned long long)ids[j],want,got);return 1;}
   }
  /* Same raw context can be re-registered. Stream identity, not pointer
   * identity, is what excludes a delayed pre-lookup result. */
  printf("actual LSC AWB registration predicate %%u checks\n",cases);return 0;
}
'''
class LSCAWBRegister(unittest.TestCase):
    def test_exact_delta(self):
        s=SOURCE.read_text()
        self.assertEqual(s.count(NEW_SAMPLE),1);self.assertEqual(s.count(NEW_GATE),1)
        self.assertIn(blob(prior_lsc_awb_register(s)),PINS)
    def test_actual_predicate(self):
        s=SOURCE.read_text();f=s.split('int talkman_lsc_awb(',1)[1].split('void talkman_lsc_destroy(',1)[0]
        capture=NEW_SAMPLE.split('uint64_t stream=',1)[1].split(';',1)[0] if NEW_SAMPLE in f else None
        code=HARNESS%(('uint64_t stream='+capture+';') if capture else '(void)s;',
                      NEW_GATE.split('{',1)[0] if NEW_GATE in f else OLD_GATE.split('{',1)[0])
        with tempfile.TemporaryDirectory() as td:
            src=Path(td)/'awb.c';exe=Path(td)/'awb';src.write_text(code)
            subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-O2',str(src),'-o',str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
    def test_original_lifecycle_and_valid_invalid_paths(self):
        s=SOURCE.read_text();f=s.split('int talkman_lsc_awb(',1)[1].split('void talkman_lsc_destroy(',1)[0]
        self.assertIn('s->temporal_stream=++last_temporal_stream;',s)
        self.assertIn('memset(s,0,sizeof(*s));',s)
        before=f.index('uint32_t fp=s?s->fingerprint:0;')
        lookup=f.index('talkman_awb_applied_lookup(')
        after=f.index('pthread_mutex_lock(&guard);s=find_context(ctx);')
        self.assertLess(f.index('int result=original(ctx,data);'),before)
        self.assertLess(before,lookup);self.assertLess(lookup,after)
        self.assertIn('if(valid){memcpy(s->awb_gains,gains,sizeof(gains));s->awb_valid=1;',f)
        self.assertIn('if(supported&&valid&&prop("persist.camera.talkman.winlsc"))',f)
        self.assertIn('return result;',f)
if __name__=='__main__':unittest.main(verbosity=2)
