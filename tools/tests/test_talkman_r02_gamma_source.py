"""R02 existing same-statistics identity and neutral source scalar only."""
from hashlib import sha1
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]
CAMERA=ROOT/('camera-clark' if (ROOT/'camera-family.mk').is_file() else 'camera')
SOURCE=CAMERA/'windows_awb/windows_awb_bridge.c'
PINS={'8049883fd9d154ff0da403364a78cdb49eb44794',
      '950e38226d408acbfcccb145a5e3fe82b96d16ba'}
DELTA=' gamma_ok=gamma_ok&&gamma&&gamma->frame==r->frame&&gamma->sequence==r->sequence;\n'
STORE=' l->gamma_valid=gamma_ok?1u:0u;if(gamma_ok)memcpy(l->gamma,gamma->byte_curve,256);\n'

def blob(data):
    if isinstance(data,str):data=data.encode()
    return sha1(b'blob '+str(len(data)).encode()+b'\0'+data).hexdigest()

def prior_r02_bridge(source):
    """For earlier AWB test, only restore the exact reviewed R02 delta."""
    if DELTA not in source:
        return source
    if source.count(DELTA)!=1 or DELTA+STORE not in source:
        raise AssertionError('R02 delta not at exact reviewed site')
    return source.replace(DELTA,'',1)

HARNESS=r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "awb_protocol.h"
#include "gamma_protocol.h"
#include "talkman_3a_live.h"
static void actual_publish(struct talkman_3a_live *l,const struct talkman_awb_reply *r,
                           const struct talkman_gamma_reply *gamma,int gamma_ok) {
  (void)r; /* Original unfixed scalar does not consult the existing AWB argument. */
%s
}
int main(void) {
  unsigned cases=0;
  uint32_t ids[]={0,1,7,17,0x7fffffffu,0x80000000u,0xfffffffeu,0xffffffffu};
  for(unsigned a=1;a<8;a++)for(unsigned b=0;b<8;b++)for(unsigned c=1;c<8;c++)for(unsigned d=0;d<8;d++)for(int ok=0;ok<2;ok++){
    struct talkman_awb_reply r={.frame=ids[a],.sequence=ids[b]};
    struct talkman_gamma_reply gamma={.frame=ids[c],.sequence=ids[d]};
    memset(gamma.byte_curve,0x5a,sizeof gamma.byte_curve);
    struct talkman_3a_live live={0};memset(live.gamma,0x7b,sizeof live.gamma);
    live.gamma_valid=1; // prior valid slot must be invalidated on mismatch
    actual_publish(&live,&r,&gamma,ok);++cases;
    int want=ok&&r.frame==gamma.frame&&r.sequence==gamma.sequence;
    if(live.gamma_valid!=(unsigned)want){
      fprintf(stderr,"case %%u invalid identity r=%%u/%%u gamma=%%u/%%u ok=%%d\n",cases,r.frame,r.sequence,gamma.frame,gamma.sequence,ok);return 1;
    }
    for(unsigned i=0;i<sizeof live.gamma;i++)assert(live.gamma[i]==(want?0x5a:0x7b));
  }
  /* Caller always passes nonnull gamma; verify false short-circuit remains. */
  struct talkman_3a_live live={.gamma_valid=1};struct talkman_awb_reply r={.frame=1};
  actual_publish(&live,&r,NULL,0);assert(!live.gamma_valid);++cases;
  printf("actual R02 identity %%u checks\n",cases);
}
'''

class R02GammaSource(unittest.TestCase):
    def test_exact_delta(self):
        s=SOURCE.read_text()
        self.assertEqual(s.count(DELTA),1)
        self.assertIn(DELTA+STORE,s)
        self.assertIn(blob(prior_r02_bridge(s)),PINS)
        self.assertEqual(blob((CAMERA/'windows_arc/talkman_3a_live.h').read_bytes()),'17eb5cafb814195ad017b0953ee034e6abc543ac')
    def test_actual_identity(self):
        s=SOURCE.read_text()
        writer=s[s.index('static void publish_3a_live('):s.index('static uint64_t now_us(')]
        self.assertIn(STORE,writer)
        actual=(DELTA if DELTA in writer else '')+STORE
        with tempfile.TemporaryDirectory() as td:
            src=Path(td)/'r02.c';exe=Path(td)/'r02';src.write_text(HARNESS%actual)
            cmd=['cc','-std=c11','-Wall','-Wextra','-Werror','-O2']
            for path in ('windows_awb','windows_gamma','windows_arc'):cmd+=['-I'+str(CAMERA/path)]
            subprocess.run(cmd+[str(src),'-o',str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
    def test_genuine_request_and_compact_validation(self):
        s=SOURCE.read_text()
        a=s[s.index('static int calculate(struct connection'):s.index('static int completed_write_all')]
        g=s[s.index('static int calculate_gamma('):s.index('static int kelvin_full_query(',s.index('static int calculate_gamma('))]
        self.assertIn('full->sequence!=q->sequence||full->frame!=q->frame',a)
        self.assertIn('.sequence=q->sequence,.frame=q->frame',a)
        self.assertIn('{(uint8_t *)q+4,sizeof(*q)-4}',g)
        self.assertIn('r->sequence!=q->sequence||r->frame!=q->frame',g)
        self.assertIn('s->gamma_time&&now>=s->gamma_time&&now-s->gamma_time<=250000u&&s->gamma.magic==TALKMAN_GAMMA_MAGIC&&!s->gamma.status',s)
if __name__=='__main__':unittest.main(verbosity=2)
