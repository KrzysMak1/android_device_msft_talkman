#!/usr/bin/env python3
"""Neutral publication/getter regression, without native sensor execution.

Extract the existing public scalar clamp, atomic stores and getters only.
Test-only hooks schedule another real atomic operation at deterministic points;
no register programming, owner inputs, sensor/table code or phone is used.
"""
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest


def scalar_source(source):
    # Deliberately exclude all sensor tables, register writes and tuning.
    defines = re.search(r'^#define DUCATI_MAX_SENSOR_DIGITAL .+$', source, re.M).group()
    fields = '\n'.join(re.findall(r'^static uint32_t measured_[^;]+;', source, re.M))
    getters = '\n'.join(re.search(
        r'__attribute__\(\(visibility\("default"\)\)\) uint(?:32|64)_t '
        + name + r'\(void\)\s*\{[^}]+\}', source).group()
        for name in ('talkman_ducati_gain_q8', 'talkman_ducati_components_q8'))
    clamp = re.search(r'    if \(gain > 240U\).*?digital_gain = DUCATI_MAX_SENSOR_DIGITAL;',
                      source, re.S).group()
    fill = source.split('static int fill_exposure(', 1)[1].split('static void initialize(', 1)[0]
    # Only the existing scalar publication lines, from the actual fill path.
    stores = '\n'.join(re.findall(r'^    __atomic_store_n\(.*;$', fill, re.M))
    if not fields or not stores:
        raise ValueError('scalar publication source not found; audit the changed path')
    return '\n'.join((defines, fields, getters,
        'void publish_scalar(uint32_t gain, uint32_t digital_gain) {', clamp, stores, '}'))


HARNESS = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static void after_read(void);
static void after_store(void);
#define __atomic_load_n(ptr,order) ({ uint32_t v = __atomic_load_n((ptr),(order)); after_read(); v; })
#define __atomic_store_n(ptr,val,order) do { __atomic_store_n((ptr),(val),(order)); after_store(); } while(0)
@@SCALAR@@
#undef __atomic_load_n
#undef __atomic_store_n
static int read_hook, store_hook;
static uint64_t observed;
static void after_read(void) { if (read_hook) { read_hook=0; publish_scalar(224,511); } }
static void after_store(void) { if (store_hook) { store_hook=0; observed=talkman_ducati_components_q8(); } }
static uint64_t pair(uint32_t ag, uint32_t dg) { return ((uint64_t)ag << 32) | dg; }
static int complete(uint64_t result) {
    if (result==pair(256,256)||result==pair(2048,511)) return 0;
    fprintf(stderr,"hybrid pair %u/%u was not published\n",(unsigned)(result>>32),(unsigned)result);
    return 1;
}
int main(int argc, char **argv) {
    if(argc!=2) return 2;
    if(!strcmp(argv[1],"reader")) {
        publish_scalar(0,256); read_hook=1;
        return complete(talkman_ducati_components_q8());
    }
    if(!strcmp(argv[1],"writer")) {
        publish_scalar(0,256); store_hook=1;
        publish_scalar(224,511); return complete(observed);
    }
    if(!strcmp(argv[1],"values")) {
        const uint32_t analog[] = {256,273,292,315,341,372,409,455,512,585,682,819,1024,1365,2048,4096};
        if(talkman_ducati_components_q8()||talkman_ducati_gain_q8()) return 3;
        for(uint32_t g=0;g<257;g++) {
            uint32_t input_g=g==256?UINT32_MAX:g;
            uint32_t expected_ag=analog[g>=240?15:g/16];
            for(uint32_t d=0;d<514;d++) {
                uint32_t input_d=d==513?UINT32_MAX:d;
                uint32_t expected_dg=d<256?256:d>511?511:d;
                publish_scalar(input_g,input_d);
                if(talkman_ducati_gain_q8()!=expected_ag || talkman_ducati_components_q8()!=pair(expected_ag,expected_dg)) {
                    fprintf(stderr,"ABI/value mismatch input %u/%u\n",input_g,input_d); return 4;
                }
            }
        }
        printf("%u scalar cases, startup zero\n",257u*514u); return 0;
    }
    return 2;
}
'''


class GainPairTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        root = Path(__file__).resolve().parents[2]
        src = next(p for p in (root/'camera/sensors/ducati/ducati_lib.c',
                              root/'camera-clark/sensors/ducati/ducati_lib.c') if p.is_file())
        c_source = Path(cls.tmp.name)/'gain_pair.c'
        c_source.write_text(HARNESS.replace('@@SCALAR@@', scalar_source(src.read_text())))
        cls.binary = Path(cls.tmp.name)/'gain_pair'
        subprocess.run([os.environ.get('CC','cc'), '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                        str(c_source), '-o', str(cls.binary)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_case(self, case):
        result = subprocess.run([str(self.binary),case], capture_output=True,text=True)
        self.assertEqual(result.returncode,0,result.stderr)
        if result.stdout:
            print(result.stdout.strip())

    def test_reader_interleaving(self):
        self.run_case('reader')

    def test_writer_interleaving(self):
        self.run_case('writer')

    def test_values_and_zero(self):
        self.run_case('values')


if __name__ == '__main__':
    unittest.main()
