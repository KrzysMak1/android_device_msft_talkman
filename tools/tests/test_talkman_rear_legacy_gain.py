"""Selected rear gain publication scalar only; no native sensor/fill execution."""
from hashlib import sha1
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]
CAMERA=ROOT/('camera-clark' if (ROOT/'camera-family.mk').is_file() else 'camera')
SOURCE=CAMERA/'sensors/imx230_long_exposure/imx230_longexp_wrapper.c'
PIN='672613f23a141c17a5f07da39147a6234a6702d1'
STATE='static uint32_t last_matched_analog_code,last_matched_digital_code;\n'
MATCH='''                last_matched_analog_code=gain;
                last_matched_digital_code=digital_gain;
'''
INVALIDATE='''    /* Do not feed a previously matched gain to color/LSC/gamma when the
     * newly accepted register pair differs and no calculator record matches.
     * An unmatched repeat of the same known pair keeps the old legacy path. */
    if(!legacy_published&&(gain!=last_matched_analog_code||digital_gain!=last_matched_digital_code)) {
        __atomic_store_n(&last_sensor_gain_q8,0,__ATOMIC_RELEASE);
        __atomic_store_n(&last_sensor_components,0,__ATOMIC_RELEASE);
    }
'''

def blob(s):
    b=s.encode();return sha1(b'blob '+str(len(b)).encode()+b'\0'+b).hexdigest()


def extracted(source):
    # Actual legacy ring selection from the successful-fill block. The scalar
    # fixture excludes the unrelated precise register/time/history part; its
    # original line-mismatch continue and final break remain in place.
    start=source.index('struct gain_record {')
    end=source.index('static pthread_mutex_t gain_lock=',start)
    decl=source[start:end]
    start=source.index('static uint32_t last_sensor_gain_q8;')
    end=source.index('static struct talkman_gain_snapshot',start)
    decl+=source[start:end]
    start=source.index('    int legacy_published=0;')
    end=source.index('            struct timespec now;',start)
    body=source[start:end]+'            break;\n        }\n    }\n'
    after=source.index('    if(last_exposure_program.version==2)',end)
    # Include the exact newly appended guard, if present. RED uses the exact
    # old source, which contains no guard; the same cases are run unchanged.
    guard_start=source.find('    /* Do not feed a previously matched gain',end,after)
    if guard_start!=-1:body+=source[guard_start:after]
    return decl+'\nstatic void publish(uint32_t gain,uint32_t digital_gain,uint32_t requested_lines) {\n'+body+'}\n'

HARNESS=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
%s
static unsigned cases;
static void valid(uint32_t g,uint32_t a,uint32_t d) {
  cases++;
  if(__atomic_load_n(&last_sensor_gain_q8,__ATOMIC_ACQUIRE)!=g ||
     __atomic_load_n(&last_sensor_components,__ATOMIC_ACQUIRE)!=(((uint64_t)a<<32)|d)){
    fprintf(stderr,"case %%u expected %%u/%%u/%%u got %%u/%%u/%%u\n",cases,g,a,d,last_sensor_gain_q8,
      (uint32_t)(last_sensor_components>>32),(uint32_t)last_sensor_components);
    assert(0);
  }
}
static void add(uint32_t a,uint32_t d,uint32_t g,uint32_t aq,uint32_t dq,uint32_t lines) {
  gain_records[gain_cursor++%%8]=(struct gain_record){a,d,g,aq,dq,0,lines};
}
int main(void) {
  publish(11,99,1);valid(0,0,0); // startup, no known pair
  for(unsigned seed=1;seed<256;seed++) {
    memset(gain_records,0,sizeof gain_records);gain_cursor=seed;
    unsigned a=100+seed,d=200+seed, q=300+seed,aq=400+seed,dq=500+seed;
    add(a,d,q,aq,dq,7);publish(a,d,7);valid(q,aq,dq);
    publish(a,d,8);valid(q,aq,dq); // same register pair, differing lines
    memset(gain_records,0,sizeof gain_records);
    publish(a,d,1);valid(q,aq,dq); // unmatched but same known raw pair
    publish(a+1,d,10);valid(0,0,0); // accepted distinct analog, no record
    publish(a,d,1);valid(0,0,0); // old pair cannot resurrect zero
    add(a,d,q,aq,dq,20);publish(a,d,4);valid(q,aq,dq); // republish
    memset(gain_records,0,sizeof gain_records);add(a,d+1,0,1,1,4);
    publish(a,d+1,4);valid(0,0,0); // changed digital; zero q8 not a match
    add(a,d,q,aq,dq,21);add(a,d,q+1,aq+1,dq+1,22);
    publish(a,d,21);valid(q+1,aq+1,dq+1); // existing newest legacy pair wins
    // Ring evicts previous match; same known pair still preserves old data.
    for(unsigned i=0;i<8;i++)add(a+2,d+2,3,4,5,3);
    publish(a,d,21);valid(q+1,aq+1,dq+1);
    publish(a,d+2,6);valid(0,0,0); // one differing register code only
    publish(a+2,d+2,3);valid(3,4,5); // known ring pair returns valid
  }
  printf("actual legacy scalar %%u checks\n",cases);
}
'''

class RearGainValidity(unittest.TestCase):
    def test_exact_delta(self):
        s=SOURCE.read_text()
        for delta in (STATE,MATCH,INVALIDATE):self.assertEqual(s.count(delta),1)
        self.assertIn('static uint64_t last_sensor_components __attribute__((aligned(8)));\n'+STATE,s)
        self.assertIn('            if(!legacy_published) {\n'+MATCH,s)
        self.assertIn('    }\n'+INVALIDATE+'    if(last_exposure_program.version==2)',s)
        self.assertEqual(blob(s.replace(STATE,'').replace(MATCH,'').replace(INVALIDATE,'')),PIN)
    def test_actual_scalar(self):
        with tempfile.TemporaryDirectory() as td:
            src=Path(td)/'gain.c';exe=Path(td)/'gain';src.write_text(HARNESS%extracted(SOURCE.read_text()))
            subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-O2',str(src),'-o',str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
    def test_failure_and_precise_history_untouched(self):
        s=SOURCE.read_text()
        fill=s[s.index('static int fill_long_exposure('):s.index('static int expected_library')]
        at=fill.index('    pthread_mutex_lock(&gain_lock);')
        self.assertIn('if (result < 0) return result;',fill[:at])
        self.assertIn('return -EINVAL;',fill[:at]);self.assertIn('return -ENOTSUP;',fill[:at]);self.assertIn('return -ERANGE;',fill[:at])
        self.assertLess(fill.index('last_gain_snapshot,0'),fill.index('int legacy_published=0;'))
        self.assertLess(fill.index('if(gain_records[i].lines!=requested_lines)continue;'),fill.index('if(last_exposure_program.version==2)'))
        self.assertLess(fill.index('if(last_exposure_program.version==2)'),fill.index('pthread_mutex_unlock(&gain_lock);'))
        self.assertIn('return 0;',fill[fill.index('pthread_mutex_unlock(&gain_lock);'):])

if __name__=='__main__':unittest.main(verbosity=2)
