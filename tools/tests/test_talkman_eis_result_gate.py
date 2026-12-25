#!/usr/bin/env python3
"""Exercise the existing result gate with neutral sentinels, never the EIS model."""
import argparse
import pathlib
import re
import subprocess
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
source_dir = next((p for p in (root/'camera'/'eis', root/'camera-clark'/'eis') if p.is_dir()), None)
remaining = []
if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('source', type=pathlib.Path, nargs='?', default=source_dir)
    arg, remaining = parser.parse_known_args()
    source_dir = arg.source
if source_dir is None:
    raise RuntimeError('missing public camera source directory')
CLARK = (source_dir/'talkman_wineis_clark.c').read_text()
MODEL = (source_dir/'talkman_wineis.c').read_text()


def block(source, marker):
    start = source.index(marker)
    opening = source.index('{', start)
    depth = 1
    p = opening + 1
    while depth:
        depth += (source[p] == '{') - (source[p] == '}')
        p += 1
    return source[start:p]


def gate():
    start = CLARK.index('const int frame_rc = wineis_frame(')
    return block(CLARK[start:], 'if (')


class ResultGate(unittest.TestCase):
    def test_real_model_can_fail_before_result_initialization(self):
        frame = block(MODEL, 'int wineis_frame(')
        self.assertLess(frame.index('return WINEIS_INVALID;'), frame.index('memset(result, 0, sizeof(*result));'))
        self.assertLess(frame.index('return WINEIS_MISSING_WINDOW;'), frame.index('memset(result, 0, sizeof(*result));'))
        valid = block(MODEL, 'static int valid_window(')
        self.assertIn('window->samples[i].rate[axis] < -8388608', valid)
        self.assertIn('window->samples[i].rate[axis] > 8388608', valid)

    def test_native_fallback_unchanged(self):
        make = block(CLARK, 'static const char *make_candidate(')
        self.assertLess(make.index('pending = (struct candidate){0};'), make.index('const int frame_rc = wineis_frame('))
        self.assertLess(make.index(gate()), make.index('pending.identity = identity;'))
        process = block(CLARK, 'EXPORT int eis2_process(')
        self.assertLess(process.index('native_process(state, times, output)'), process.index('make_candidate('))
        self.assertIn('return rc;', process)

    def test_actual_gate_short_circuits_result_reads(self):
        # Preserve the exact if expression; only replace the member read and
        # matrix consumer by counters. This proves evaluation order without UB.
        original = gate()
        self.assertEqual(original.count('result.held'), 1)
        self.assertEqual(original.count('result.matrix'), 1)
        predicate = original.replace('result.held','read_held(held)').replace(
            'wineis_c2d_matrix(&geometry, result.matrix, pending.windows)', 'read_matrix(matrix_ok)')
        source = r'''
#include <stdbool.h>
#include <stdio.h>
#include "talkman_wineis.h"
#include "talkman_wineis_re16.h"
static unsigned held_reads, matrix_reads;
static int read_held(int held) { ++held_reads; return held; }
static bool read_matrix(bool okay) { ++matrix_reads; return okay; }
static bool actual(int frame_rc,int held,bool re16,bool matrix_ok) {
 GATE
 return true;
}
int main(void) {
 unsigned cases=0, failed=0;
 const int statuses[]={WINEIS_OK,WINEIS_INVALID,WINEIS_MISSING_WINDOW,-1,1,99};
 for(unsigned s=0;s<sizeof statuses/sizeof statuses[0];++s)
 for(int held=0;held<2;++held) for(int re16=0;re16<2;++re16) for(int matrix=0;matrix<2;++matrix) {
  const int status=statuses[s];
  held_reads=matrix_reads=0;
  const bool policy=status==WINEIS_OK && (re16 || !held);
  const bool actual_result=actual(status,held,re16,matrix);
  ++cases;
  if(actual_result!=(policy && matrix) || held_reads!=(unsigned)(status==WINEIS_OK) || matrix_reads!=(unsigned)policy) {
   ++failed;
   fprintf(stderr,"status=%d held=%d re16=%d matrix=%d readHeld=%u readMatrix=%u accepted=%d\n",status,held,re16,matrix,held_reads,matrix_reads,actual_result);
  }
 }
 if(failed){fprintf(stderr,"%u/%u gate cases failed\n",failed,cases);return 1;}
 printf("%u gate cases passed\n",cases);return 0;
}
'''
        self.assertIn('return "matrix";', predicate)
        predicate=predicate.replace('return "matrix";', 'return false;')
        source=source.replace('GATE',predicate)
        with tempfile.TemporaryDirectory() as d:
            p=pathlib.Path(d)
            (p/'gate.c').write_text(source)
            subprocess.run(['cc','-std=c11','-O2','-Wall','-Wextra','-Werror','-fsanitize=undefined',
                            '-fno-sanitize-recover=all','-I',str(source_dir.resolve()),str(p/'gate.c'),'-o',str(p/'gate')],check=True)
            proc=subprocess.run([str(p/'gate')],capture_output=True,text=True)
            self.assertEqual(proc.returncode,0,proc.stderr)
            self.assertEqual(proc.stdout.strip(),'48 gate cases passed')


if __name__=='__main__':
    unittest.main(argv=[__file__]+remaining)
