#!/usr/bin/env python3
"""Neutral callback/flush ordering; no HAL, native channels, or phone execution."""
import argparse
import pathlib
import subprocess
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
source_dir = root/'camera'/'QCamera2'/'HAL3'
remaining = []
if __name__ == '__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('source',type=pathlib.Path,nargs='?',default=source_dir)
    arg,remaining=parser.parse_known_args()
    source_dir=arg.source
CPP=(source_dir/'QCamera3HWI.cpp').read_text()
HEADER=(source_dir/'QCamera3HWI.h').read_text()


def block(source, marker):
    start=source.index(marker)
    opening=source.index('{',start)
    p=opening+1
    depth=1
    while depth:
        depth+=(source[p]=='{')-(source[p]=='}')
        p+=1
    return source[start:p]


def flush_body():
    marker='int QCamera3HardwareInterface::flushInternal(' if 'int QCamera3HardwareInterface::flushInternal(' in CPP else 'int QCamera3HardwareInterface::flush()'
    return block(CPP, marker)


class RescueRevalidation(unittest.TestCase):
    def test_exact_late_callback_changes_activity_and_pending_state(self):
        callback=block(CPP,'void QCamera3HardwareInterface::captureResultCb(mm_camera_super_buf_t *metadata_buf,')
        self.assertLess(callback.index('pthread_mutex_lock(&mMutex);'),callback.index('handleBufferWithLock(buffer, frame_number);'))
        self.assertLess(callback.index('mRescueActivityUs = talkmanMonotonicUs();'),callback.index('pthread_mutex_unlock(&mMutex);'))
        buffer=block(CPP,'void QCamera3HardwareInterface::handleBufferWithLock(')
        self.assertIn('mPendingBuffersMap.mPendingBufferList.erase(k)',buffer)
        rescue=block(CPP,'void QCamera3HardwareInterface::rescueLostBuffers()')
        self.assertLess(rescue.index('mRescueActive = lost;'),rescue.index('pthread_mutex_unlock(&mMutex);'))
        self.assertIn('mRescueActive = false;',rescue)
        self.assertIn('pthread_cond_broadcast(&mRescueDone);',rescue)

    def test_revalidation_is_before_any_stop_and_framework_flush_keeps_signature(self):
        body=flush_body()
        self.assertIn('if (rescue &&',body)
        gate=block(body,'if (rescue &&')
        self.assertLess(body.index('pthread_mutex_lock(&mMutex);'),body.index(gate))
        self.assertLess(body.index(gate),body.index('mFlush = true;'))
        self.assertIn('pthread_mutex_unlock(&mMutex);',gate)
        self.assertIn('return 0;',gate)
        self.assertIn('int flush();',HEADER)
        self.assertIn('return flushInternal(false, 0);',block(CPP,'int QCamera3HardwareInterface::flush()'))
        wrapper=block(CPP,'int QCamera3HardwareInterface::flush(\n')
        self.assertIn('rc = hw->flush();',wrapper)
        rescue=block(CPP,'void QCamera3HardwareInterface::rescueLostBuffers()')
        self.assertLess(rescue.index('const uint64_t observedActivity = mRescueActivityUs;'),rescue.index('pthread_mutex_unlock(&mMutex);'))
        self.assertLess(rescue.index('rc = flushInternal(true, observedActivity);'),rescue.index('mRescueActive = false;'))

    def test_actual_predicate_on_callback_schedules(self):
        body=flush_body()
        # Extract the real new predicate if present; baseline has no guard.
        guard=''
        if 'if (rescue &&' in body:
            gate=block(body,'if (rescue &&')
            guard=gate[:gate.index('{')]+'{ return false; }'
        # Neutral fields mirror only the predicate. No camera or framework mocks.
        code=r'''
#include <cstdint>
#include <cstdio>
struct Pending { bool isEmpty; bool empty() const { return isEmpty; } };
struct Map { Pending mPendingBufferList; };
static bool may_flush(bool rescue,uint64_t observedActivity,uint64_t mRescueActivityUs,bool empty) {
 Map mPendingBuffersMap{{empty}};
 (void)rescue;(void)observedActivity;(void)mRescueActivityUs;(void)mPendingBuffersMap;
 GUARD
 return true;
}
int main(){
 unsigned cases=0, failures=0;
 for(bool rescue:{false,true}) for(bool changed:{false,true}) for(bool empty:{false,true}) {
  const uint64_t observed=100;
  const uint64_t after=changed?200:observed;
  const bool expected=!rescue || (!changed && !empty);
  ++cases;
  if(may_flush(rescue,observed,after,empty)!=expected){
   ++failures;std::fprintf(stderr,"rescue=%d lateProgress=%d pendingEmpty=%d expectedFlush=%d\n",rescue,changed,empty,expected);
  }
 }
 if(failures){std::fprintf(stderr,"%u/%u schedules failed\n",failures,cases);return 1;}
 std::printf("%u neutral schedules passed\n",cases);return 0;
}
'''.replace('#include <cstdio>','#include <cstdio>\n#include <initializer_list>').replace('GUARD',guard)
        with tempfile.TemporaryDirectory() as d:
            p=pathlib.Path(d)
            (p/'gate.cpp').write_text(code)
            subprocess.run(['c++','-std=c++11','-O2','-Wall','-Wextra','-Werror','-fsanitize=undefined','-fno-sanitize-recover=all',str(p/'gate.cpp'),'-o',str(p/'gate')],check=True)
            proc=subprocess.run([str(p/'gate')],capture_output=True,text=True)
            self.assertEqual(proc.returncode,0,proc.stderr)
            self.assertEqual(proc.stdout.strip(),'8 neutral schedules passed')


if __name__=='__main__':
    unittest.main(argv=[__file__]+remaining)
