#!/usr/bin/env python3
"""Compile only source-extracted EV ownership functions with neutral context tokens."""
import argparse
import pathlib
import subprocess
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
source_dir = next((p for p in (root/'camera'/'windows_aec', root/'camera-clark'/'windows_aec') if p.is_dir()), None)
remaining = []
if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('source', type=pathlib.Path, nargs='?', default=source_dir)
    arg, remaining = parser.parse_known_args()
    source_dir = arg.source
if source_dir is None:
    raise RuntimeError('missing public camera source directory')
SOURCE = (source_dir / 'aec_live.c').read_text()
NATIVE = (source_dir / 'native_controls.c').read_text()


def block(source, marker):
    start = source.index(marker)
    opening = source.index('{', start)
    depth = 1
    p = opening + 1
    while depth:
        depth += (source[p] == '{') - (source[p] == '}')
        p += 1
    return source[start:p]


def fixture():
    cache = SOURCE[SOURCE.index('static struct {void *ctx;int ev;int valid;} ev_requests[4];'):SOURCE.index('static int requested_ev(')]
    record = block(SOURCE, 'if(ctx&&type==2&&parameter){')
    close = block(SOURCE, 'void talkman_windows_aec_close(void *ctx){')
    touch = 'static struct input touch_inputs[4];' if 'touch_inputs[i].owner' in close else ''
    touch_stream = ' unsigned touch_stream_enabled;' if 'touch_stream_enabled' in close else ''
    touch_observer = ('static unsigned touch_observing;\n' + block(SOURCE, 'static void touch_update_observing(void){')) if 'touch_update_observing();' in close else ''
    return '''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
struct talkman_front_face { int dummy; };
struct input { void *owner; unsigned dummy; };
static struct input fps_inputs[4];
''' + touch + '''
struct st {void *owner; struct talkman_front_face face; struct {int version;} limits;''' + touch_stream + '''};
static struct st state[2];
''' + touch_observer + '''
static pthread_mutex_t guard = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ready = PTHREAD_COND_INITIALIZER;
static void invalidate(struct st *s) {(void)s;}
#define LOG(...) ((void)0)
static uint32_t get32(const void *p, unsigned o) {uint32_t x; memcpy(&x,(const unsigned char *)p+o,4); return x;}
''' + cache + block(SOURCE, 'static int requested_ev(') + '\n' + close + '''
static void record(void *ctx, int ev) {
 unsigned type=2; uint32_t words[3]={0,0,(uint32_t)ev}; const void *parameter=words;
''' + record + '''
}
static int expect(int got, int expected, const char *why) {
 if (got==expected) return 0;
 fprintf(stderr, "%s got=%d expected=%d\\n", why,got,expected); return 1;
}
int main(int argc, char **argv){
 if(argc!=2) return 99;
 int context[5]={0}, failures=0;
 void *a=&context[0],*b=&context[1],*c=&context[2],*d=&context[3],*e=&context[4];
 if(!strcmp(argv[1],"reuse")){
  record(a,18); talkman_windows_aec_close(a);
  failures+=expect(requested_ev(a,12),12,"retired positive context");
  record(a,-18); talkman_windows_aec_close(a);
  failures+=expect(requested_ev(a,-12),-12,"retired negative context");
 }else if(!strcmp(argv[1],"capacity")){
  record(a,18);
  record(b,-18);talkman_windows_aec_close(b);
  record(c,-18);talkman_windows_aec_close(c);
  record(d,-18);talkman_windows_aec_close(d);
  record(e,-18);
  failures+=expect(requested_ev(a,12),18,"live owner after retired peers");
  failures+=expect(requested_ev(e,-12),-18,"new owner");
 }else if(!strcmp(argv[1],"preserve")){
  record(a,18);record(b,-18);talkman_windows_aec_close(c);
  failures+=expect(requested_ev(a,12),18,"live positive");
  failures+=expect(requested_ev(b,-12),-18,"live negative");
  failures+=expect(requested_ev(a,11),11,"not clamped");
  failures+=expect(requested_ev(a,-12),-12,"wrong sign");
  talkman_windows_aec_close(a);record(a,17);
  failures+=expect(requested_ev(a,12),17,"fresh request");
  failures+=expect(requested_ev(b,-12),-18,"other live owner");
 }else return 98;
 return !!failures;
}
'''


class ContextLifetime(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        p = pathlib.Path(cls.tmp.name)
        (p/'actual.c').write_text(fixture())
        cls.bin = p/'test'
        subprocess.run(['cc','-std=c11','-pthread','-Wall','-Wextra','-Wno-unused-variable','-Wno-misleading-indentation',str(p/'actual.c'),'-o',str(cls.bin)],check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def trial(self, name):
        p = subprocess.run([str(self.bin),name],capture_output=True,text=True)
        self.assertEqual(p.returncode,0,p.stderr)

    def test_retired_context_cannot_override_new_native_ev(self):
        self.trial('reuse')

    def test_retired_slots_do_not_evict_live_owner(self):
        self.trial('capacity')

    def test_other_contexts_and_clamp_behavior_unchanged(self):
        self.trial('preserve')

    def test_actual_callback_calls_close_before_destroy(self):
        destroy=block(NATIVE, 'static uintptr_t destroy_context(void *ctx){')
        self.assertLess(destroy.index('talkman_windows_aec_close(ctx)'),destroy.index('native_destroy(ctx)'))
        self.assertIn('t[6]=(uintptr_t)destroy_context;',NATIVE)
        self.assertIn('if(tracked)talkman_windows_aec_native(',NATIVE)
        self.assertNotIn('talkman_windows_aec_close(ctx)',block(NATIVE,'static int set_control('))

    def test_cleanup_precedes_owner_lock_without_nesting(self):
        close=block(SOURCE,'void talkman_windows_aec_close(void *ctx){')
        self.assertIn('forget_ev_request(ctx)',close)
        self.assertLess(close.index('forget_ev_request(ctx)'),close.index('pthread_mutex_lock(&guard)'))
        helper=block(SOURCE,'static void forget_ev_request(void *ctx){')
        self.assertIn('pthread_mutex_lock(&ev_guard)',helper)
        self.assertIn('pthread_mutex_unlock(&ev_guard)',helper)
        self.assertNotIn('&guard',helper)

if __name__=='__main__':
    unittest.main(argv=[__file__]+remaining)
