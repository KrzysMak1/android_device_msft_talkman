#!/usr/bin/env python3
"""Exercise real SOF stable-slot writer branch with neutral events, never native ACK."""
from pathlib import Path
from hashlib import sha1
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]
CAM=ROOT/'camera-clark'
if not (CAM/'sensor_ack/sensor_ack.c').is_file():
    CAM=ROOT/'camera'
SRC=(CAM/'sensor_ack/sensor_ack.c').read_text()
OBSERVER=(CAM/'windows_gamma/isp_ioctl_observer.c').read_text()
VFE=(CAM/'windows_gamma/vfe_frame_event_core.h').read_text()
PINS={'5bc51442d52321e8e95d5a4baab5f2e0ce50d549','203b3220fd2b0d08684d9f56a07e1d10ae401d3d'}
DECL_OLD=' static uint32_t last_sof_gen[2], last_sof_seq[2], stable_sof_frames[2];\n'
DECL_NEW=DECL_OLD+' static uint32_t last_sof_frame[2];\n static uint64_t last_sof_epoch_us[2];\n'
BRANCH_OLD='''    if(changed){
     last_sof_gen[camera]=a->generation;
'''
BRANCH_NEW='''    const uint32_t delta=frame-last_sof_frame[camera];
    const int advanced=!changed&&delta&&delta<=INT32_MAX&&epoch_us>last_sof_epoch_us[camera];
    if(changed||advanced){
     last_sof_frame[camera]=frame;
     last_sof_epoch_us[camera]=epoch_us;
    }
    if(changed){
     last_sof_gen[camera]=a->generation;
'''
COUNT_OLD='    }else if(stable_sof_frames[camera]<ARC_SOF_PIPELINE_DELAY){\n'
COUNT_NEW='    }else if(advanced&&stable_sof_frames[camera]<ARC_SOF_PIPELINE_DELAY){\n'
CURRENT_OLD='    if(!changed&&stable_sof_frames[camera]>=ARC_SOF_PIPELINE_DELAY){\n'
CURRENT_NEW='    if(advanced&&stable_sof_frames[camera]>=ARC_SOF_PIPELINE_DELAY){\n'
CHANGES=((DECL_OLD,DECL_NEW),(BRANCH_OLD,BRANCH_NEW),(COUNT_OLD,COUNT_NEW),(CURRENT_OLD,CURRENT_NEW))
def blob(data):
    data=data.encode()
    return sha1(b'blob '+str(len(data)).encode()+b'\0'+data).hexdigest()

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
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "sensor_ack.h"
#include "talkman_arc_win1to1.h"
static unsigned actual(const struct talkman_sensor_ack *a,unsigned camera,
                       uint32_t frame,uint64_t epoch_us,
                       struct arc_sof_ack_entry sof_entries[2],int win1to1_on) {
 DECL
 unsigned sof_count=0;
 BRANCH
 return sof_count;
}
static unsigned checks,failures;
static void check(int yes){++checks;if(!yes)++failures;}
static void event(struct talkman_sensor_ack *a,unsigned camera,uint32_t frame,uint64_t epoch,
                  int enabled,unsigned expected_current,int valid) {
 struct arc_sof_ack_entry got[2];
 memset(got,0,sizeof got);
 unsigned count=actual(a,camera,frame,epoch,got,enabled);
 check(count==(valid?(1u+expected_current):0u));
 if(valid&&count>=1){
  check(got[0].latched_frame==frame+ARC_SOF_PIPELINE_DELAY);
  check(got[0].ack_sof_frame==frame&&got[0].epoch_us==epoch);
  check(got[0].generation==a->generation&&got[0].sequence==a->sequence);
  check(got[0].checksum==arc_sof_ack_checksum(&got[0]));
 }
 if(expected_current&&count>=2){
  check(got[1].latched_frame==frame);
  check(got[1].ack_sof_frame==frame&&got[1].epoch_us==epoch);
  check(got[1].checksum==arc_sof_ack_checksum(&got[1]));
 }
}
int main(void) {
 struct talkman_sensor_ack a={.generation=1,.sequence=1,.register_count=17,
  .monotonic_us=100,.coarse_lines=10,.analog_code=0,.digital_code={256,256,256,256}};
 event(&a,0,10,1000,1,0,1); /* new key resets */
 event(&a,0,10,1000,1,0,1); /* identical duplicate */
 event(&a,0,11,1000,1,0,1); /* advancing ID from same IRQ: not evidence */
 event(&a,0,10,1001,1,0,1); /* same ID, changed time */
 event(&a,0,13,1100,1,0,1); /* valid skipped ID, first count */
 event(&a,0,12,1200,1,0,1); /* non-forward ID cannot count */
 event(&a,0,14,1099,1,0,1); /* earlier epoch cannot count */
 event(&a,0,18,1300,1,1,1); /* second genuinely advancing distinct event */
 event(&a,0,18,1300,1,0,1); /* duplicate after stable, no current overwrite */
 event(&a,0,19,1300,1,0,1);
 event(&a,0,24,1400,1,1,1);
 ++a.sequence;
 event(&a,0,UINT32_MAX-1,2000,1,0,1); /* new valid key, baseline */
 event(&a,0,UINT32_MAX,2100,1,0,1);
 event(&a,0,1,2200,1,1,1); /* wrap skips 0 in real VFE */
 event(&a,0,1,2250,1,0,1);
 event(&a,0,5,2300,1,1,1);
 ++a.generation;a.sequence=1;
 event(&a,0,4,3000,1,0,1); /* generation reset, earlier numeric ID allowed */
 event(&a,0,7,3100,1,0,1);
 event(&a,0,8,3200,0,0,0); /* disabled path no observation */
 event(&a,0,12,3300,1,1,1); /* valid skip, no additional reset */
 a.register_count=16;
 event(&a,0,13,3400,1,0,0);
 event(&a,1,13,3400,1,0,1); /* front independent key */
 event(&a,1,16,3500,1,0,1);
 event(&a,1,20,3600,1,1,1);
 ++a.sequence;
 event(&a,1,21,3700,1,0,1);
 event(&a,1,22,3700,1,0,1);
 event(&a,1,23,3800,1,0,1);
 event(&a,1,24,3900,1,1,1);
 printf("Actual SOF distinct evidence and unchanged future checks: %u, failures=%u\n",checks,failures);
 return failures?1:0;
}
'''

class SofDistinctAck(unittest.TestCase):
    def test_exact_delta_only(self):
        old=SRC
        for before,after in CHANGES:
            self.assertEqual(old.count(after),1)
            old=old.replace(after,before,1)
        self.assertIn(blob(old),PINS)
    def test_actual_producer_timestamp_and_guards(self):
        self.assertIn('if(event.type==VFE_KERNEL_PIX_EPOCH0&&!event.id)',OBSERVER)
        self.assertIn('p.frame&&p.mono_sec>=0&&p.mono_usec>=0&&p.mono_usec<1000000&&us&&us<=vfe_observe_now()',OBSERVER)
        self.assertIn('if(emit)emit(p.frame,us);',OBSERVER)
        self.assertIn('uint32_t frame;uint8_t other[44];',VFE)
        self.assertIn('int32_t wall_sec,wall_usec,mono_sec,mono_usec;',VFE)
        fn=extract('void talkman_dng_pix_v1(',SRC)
        terms=['pthread_mutex_lock(&writer);','pthread_mutex_lock(&ack_guard);',
         'o->generation!=a->generation','a->monotonic_us&&a->monotonic_us<=epoch_us',
         'future.latched_frame=frame+ARC_SOF_PIPELINE_DELAY;', 'pthread_mutex_unlock(&ack_guard);',
         'pthread_mutex_unlock(&writer);']
        start=0
        for term in terms:
            pos=fn.find(term,start)
            self.assertGreaterEqual(pos,start,term)
            start=pos+len(term)
    def test_actual_distinct_epoch_and_future_predicates(self):
        fn=extract('void talkman_dng_pix_v1(',SRC)
        decl=DECL_NEW if DECL_NEW in fn else DECL_OLD
        branch=extract('if(win1to1_on&&a->register_count==',fn)
        code=HARNESS.replace('DECL',decl).replace('BRANCH',branch)
        with tempfile.TemporaryDirectory() as td:
            src=Path(td)/'test.c';exe=Path(td)/'test'
            src.write_text(code)
            subprocess.run(['cc','-D_GNU_SOURCE','-std=c11','-O1','-Wall','-Wextra','-Werror',
                            '-I'+str(CAM/'sensor_ack'),'-I'+str(CAM/'windows_arc'),
                            str(src),'-o',str(exe)],check=True)
            result=subprocess.run([str(exe)],capture_output=True,text=True)
            print(result.stdout.strip())
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)

if __name__=='__main__':
    unittest.main()
