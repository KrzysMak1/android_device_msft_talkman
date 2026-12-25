"""Selected LSC total sensor gain route, neutral extracted scalar only."""
from hashlib import sha1
from pathlib import Path
import subprocess
import tempfile
import unittest
from test_talkman_lsc_awb_register import prior_lsc_awb_register

ROOT=Path(__file__).resolve().parents[2]
CAMERA=ROOT/('camera-clark' if (ROOT/'camera-family.mk').is_file() else 'camera')
SOURCE=CAMERA/'windows_lsc/lsc_isp_bridge.c'
PINS={'5d5043532bcac7715ba388834198c9d85bc6327f',
      'dcc30fea8f92bed9dec464c4f7167ccb76435ca7'}
OLD=''' if(!sensor&&prop("persist.camera.talkman.winlscgain")) {
  uint64_t (*components)(void)=dlsym(handle,"talkman_sensor_components_q8");
  uint64_t pair=components?components():0;
  uint32_t analog=pair>>32,digital=(uint32_t)pair;
  if(analog>=256&&analog<=2048&&digital>=256&&digital<=UINT16_MAX) {'''
NEW=''' if(prop("persist.camera.talkman.winlscgain")) {
  uint64_t (*components)(void)=dlsym(handle,sensor?"talkman_ducati_components_q8":"talkman_sensor_components_q8");
  uint64_t pair=components?components():0;
  uint32_t analog=pair>>32,digital=(uint32_t)pair;
  if(analog>=256&&analog<=2048&&digital>=256&&digital<=(sensor?511u:UINT16_MAX)) {'''
OLD_LOG='  LOG("LSC_GAIN_INPUT sensor=0 source=windows-q8-product gainQ8=%u",request.gain_q8);'
NEW_LOG='  LOG("LSC_GAIN_INPUT sensor=%u source=windows-q8-product gainQ8=%u",front,request.gain_q8);'

def blob(s):
    if isinstance(s,str):s=s.encode()
    return sha1(b'blob '+str(len(s)).encode()+b'\0'+s).hexdigest()

def prior_front_lsc_gain(source):
    if NEW not in source:
        return source
    if source.count(NEW)!=1 or source.count(NEW_LOG)!=1:
        raise AssertionError('Front LSC gain delta not at exact reviewed site')
    return source.replace(NEW,OLD,1).replace(NEW_LOG,OLD_LOG,1)


def extracted(source):
    # Copy only the actual route, numeric range, product and return. Do not
    # load a sensor library, a native pipeline or an original math worker.
    a=source.split('static uint32_t measured_gain_q8(',1)[1].split('static uint32_t fnv(',1)[0]
    route=a[a.index(' if(!sensor&&prop(') if ' if(!sensor&&prop(' in a else a.index(' if(prop('):].split('\n',1)[0]
    rd=a[a.index('  uint32_t analog=pair>>32'):a.index('    if(windows_used)*windows_used=1;')]
    return route+'\n'+rd+'    return gain;\n   }\n  }\n }\n return 0;\n'

HARNESS=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
static int enabled;
static int prop(const char *name){(void)name;return enabled;}
static uint32_t actual(unsigned sensor,uint64_t pair){
%s
}
static unsigned checks;
static int check(unsigned s,unsigned enable,uint32_t a,uint32_t d){
 enabled=enable;
 uint32_t want=0;
 if(enable&&a>=256&&a<=2048&&d>=256&&d<=(s?511u:65535u)){
   uint32_t g=(a*d)>>8;if(g<=255*256)want=g;
 }
 uint32_t got=actual(s,((uint64_t)a<<32)|d);++checks;
 if(want!=got){fprintf(stderr,"sensor=%%u property=%%u AG=%%u DG=%%u expected=%%u actual=%%u\n",s,enable,a,d,want,got);return 1;}
 return 0;
}
int main(void){
  /* Existing front scalar getter returns only AG=2048 for this actual
   * admissible coherent pair; zero from extracted route means fallback. */
  enabled=1;uint32_t normal=actual(1,((uint64_t)2048<<32)|511u);
  if(!normal)normal=2048;
  if(normal!=4088){fprintf(stderr,"front total expected=4088 actual route/fallback=%%u\n",normal);return 1;}
  ++checks;
  const uint32_t dgs[]={0,255,256,257,511,512,65535,65536,UINT32_MAX};
  for(unsigned s=0;s<2;s++)for(unsigned on=0;on<2;on++){
    for(unsigned a=0;a<4097;a++)for(unsigned d=0;d<sizeof dgs/sizeof dgs[0];d++)if(check(s,on,a,dgs[d]))return 1;
    for(unsigned code=0;code<=224;code+=16){unsigned a=65536u/(256u-code);
      for(unsigned d=0;d<=520;d++)if(check(s,on,a,d))return 2;
      if(!s)for(unsigned d=256;d<=65535;d+=63)if(check(s,on,a,d))return 3;
    }
  }
  printf("actual LSC total gain %%u checks\n",checks);
  return 0;
}
'''

class FrontLSCGain(unittest.TestCase):
    def test_exact_delta(self):
        s=SOURCE.read_text()
        self.assertEqual(s.count(NEW),1);self.assertEqual(s.count(NEW_LOG),1)
        self.assertIn(blob(prior_front_lsc_gain(prior_lsc_awb_register(s))),PINS)
        self.assertEqual(blob((CAMERA/'windows_lsc/lsc_live_pair.h').read_bytes()),'d0a0110cbefd486ceadd1e146da3112538796eed')
    def test_actual_numeric_route(self):
        with tempfile.TemporaryDirectory() as td:
            src=Path(td)/'gain.c';exe=Path(td)/'gain';src.write_text(HARNESS%extracted(SOURCE.read_text()))
            subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-O2',str(src),'-o',str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
    def test_exact_existing_fallback_and_consumers(self):
        s=SOURCE.read_text();f=s.split('static uint32_t measured_gain_q8(',1)[1].split('static uint32_t fnv(',1)[0]
        self.assertIn('if(windows_used)*windows_used=0;',f)
        self.assertIn('if(!handle)return 0;',f)
        self.assertIn('uint64_t pair=components?components():0;',f)
        self.assertIn('if(windows_used)*windows_used=1;\n    dlclose(handle);\n    return gain;',f)
        self.assertIn('uint32_t (*get)(void)=dlsym(handle,sensor?"talkman_ducati_gain_q8":"talkman_sensor_gain_q8");\n uint32_t gain=get?get():0;dlclose(handle);return gain;',f)
        self.assertIn('uint32_t gain=native_gain?0:measured_gain_q8(front,NULL);',s)
        self.assertIn('uint32_t actual_gain=native_gain?0:measured_gain_q8(front,&windows_gain);\n if(actual_gain>=256&&actual_gain<=65535)gain=actual_gain/256.f;',s)
        self.assertIn('request.gain_q8=snapshot.original_lux_gain_q8;',s)
        self.assertIn('if(!use_lux&&windows_gain&&',s)
if __name__=='__main__':unittest.main(verbosity=2)
