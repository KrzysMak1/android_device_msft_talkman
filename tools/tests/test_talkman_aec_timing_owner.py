#!/usr/bin/env python3
"""Bounded native-context lifetime regression using the real cache critical sections.

The fixture feeds neutral validated snapshot structs. It does not construct an
AIS packet/context, run a native callback, or claim physical exposure binding.
"""
import argparse
import pathlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
SOURCE = next((p for p in (ROOT / 'camera' / 'windows_aec', ROOT / 'camera-clark' / 'windows_aec') if p.is_dir()), None)
REMAINING = []
if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('source', type=pathlib.Path, nargs='?', default=SOURCE)
    opts, REMAINING = parser.parse_known_args()
    SOURCE = opts.source
if SOURCE is None:
    raise RuntimeError('missing selected camera source')
SOURCE = SOURCE.resolve()
PROBE = (SOURCE / 'ais_probe.c').read_text()
NATIVE = (SOURCE / 'native_controls.c').read_text()


def block(source, marker):
    start = source.index(marker)
    opening = source.index('{', start)
    depth = 1
    p = opening + 1
    while depth:
        depth += (source[p] == '{') - (source[p] == '}')
        p += 1
    return source[start:p]


def critical_section(source, marker):
    fn = block(source, marker)
    return fn[fn.index('pthread_mutex_lock(&timing_guard);'):fn.index('pthread_mutex_unlock(&timing_guard);') + len('pthread_mutex_unlock(&timing_guard);')]


def fixture():
    storage = PROBE[PROBE.index('static pthread_mutex_t timing_guard'):PROBE.index('__attribute__((visibility("hidden")))\nvoid talkman_aec_mode_event_v1')]
    return '''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <pthread.h>
#include "physical_timing.h"
''' + storage + block(PROBE, 'void talkman_aec_mode_close_v1(') + '\n' + block(PROBE, 'int talkman_aec_timing_v1(') + '''
static void save_auto(void *ctx, unsigned profile, struct talkman_aec_timing t) {
''' + critical_section(PROBE, 'static void publish_timing(') + '''
 (void)ctx; /* baseline cache does not yet retain the owner. */
}
static void save_mode(void *ctx, unsigned profile, struct talkman_aec_timing t) {
''' + critical_section(PROBE, 'void talkman_aec_mode_event_v1(') + '''
}
static struct talkman_aec_timing rear(uint32_t vt, uint32_t fll) {
 return (struct talkman_aec_timing){.version=1,.profile=0,.frame=12,.lines=1000,
   .line_length=6024,.vt_clock=vt,.frame_length=fll,.monotonic_us=1000000};
}
static struct talkman_aec_timing front(void) {
 return (struct talkman_aec_timing){.version=1,.profile=1,.frame=13,.lines=1000,
   .line_length=2750,.vt_clock=168000000,.frame_length=2037,.monotonic_us=1000000};
}
static int get(unsigned p, struct talkman_aec_timing *t) {
 return talkman_aec_timing_v1(p, 900000, 1100000, 1000, t);
}
static uint32_t exposure(struct talkman_aec_timing t) {
 uint32_t us=0;
 assert(!talkman_timing_exposure(&t,t.profile,900000,1100000,1000,&us));
 return us;
}
int main(int argc, char **argv) {
 assert(argc==2); int a=1,b=2,c=3;
 struct talkman_aec_timing s, t=rear(600000000,4150), next=rear(360000000,4200), f=front();
 struct talkman_aec_timing ma=t, mb=f;
 ma.version=mb.version=3; ma.frame=mb.frame=0;
 if(!strcmp(argv[1],"reconfigure")) {
   save_mode(&a,0,ma); save_auto(&a,0,t);
   assert(!get(0,&s)); assert(exposure(s)==10040);
   talkman_aec_mode_close_v1(&a); /* pre-native-set reconfigure, same stream start */
   assert(!mode_owner[0] && modes[0].version==0);
   s=t;
   assert(get(0,&s)!=0); assert(!memcmp(&s,&t,sizeof(s))); /* old clocks unavailable */
   ma=next; ma.version=3; ma.frame=0; save_mode(&a,0,ma); save_auto(&a,0,next);
   assert(!get(0,&s)); assert(exposure(s)==16733);
 }else if(!strcmp(argv[1],"destroy")) {
   save_auto(&a,0,t); save_mode(&a,0,ma); save_auto(&b,1,f); save_mode(&b,1,mb);
   talkman_aec_mode_close_v1(&a); /* destroy callback for actual owner only */
   assert(get(0,&s)!=0); assert(!get(1,&s) && s.profile==1);
   assert(!mode_owner[0] && mode_owner[1]==&b && modes[1].version==3);
 }else if(!strcmp(argv[1],"replace")) {
   save_auto(&a,0,t); save_mode(&a,0,ma);
   save_auto(&b,0,next); save_mode(&b,0,ma); save_auto(&c,1,f); save_mode(&c,1,mb);
   talkman_aec_mode_close_v1(&a); /* retired previous owner cannot wipe new owner */
   assert(!get(0,&s) && exposure(s)==16733); assert(!get(1,&s));
   assert(mode_owner[0]==&b && mode_owner[1]==&c);
   talkman_aec_mode_close_v1(&b);
   assert(get(0,&s)!=0 && !get(1,&s)); assert(mode_owner[1]==&c);
 }else if(!strcmp(argv[1],"freshness")) {
   save_auto(&a,0,t); talkman_aec_mode_close_v1(&b);
   assert(!talkman_aec_timing_v1(0,900000,1250000,1000,&s));
   assert(talkman_aec_timing_v1(0,900000,1250001,1000,&s)!=0);
   assert(talkman_aec_timing_v1(0,1000001,1100000,1000,&s)!=0);
   assert(talkman_aec_timing_v1(0,900000,1100000,1001,&s)!=0);
   assert(talkman_aec_timing_v1(1,900000,1100000,1000,&s)!=0);
   assert(!get(0,&s));
 }else return 99;
 return 0;
}
'''


class TimingOwner(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        base = pathlib.Path(cls.tmp.name)
        (base / 'fixture.c').write_text(fixture())
        cls.binary = base / 'fixture'
        subprocess.run(['cc','-std=c11','-pthread','-Wall','-Wextra','-Werror','-I',str(SOURCE),str(base/'fixture.c'),'-o',str(cls.binary)],check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def trial(self, name):
        p = subprocess.run([str(self.binary), name], capture_output=True, text=True, cwd=self.tmp.name)
        self.assertEqual(p.returncode, 0, p.stderr)

    def test_existing_native_lifecycle(self):
        set_control = block(NATIVE, 'static int set_control(')
        self.assertIn('reconfigure=tracked&&word(parameter,0)==40;', set_control)
        self.assertLess(set_control.index('if(reconfigure)talkman_aec_mode_close_v1(ctx);'), set_control.index('int result=native_set(parameter,out,ctx);'))
        destroy = block(NATIVE, 'static uintptr_t destroy_context(')
        self.assertLess(destroy.index('talkman_aec_mode_close_v1(ctx);'), destroy.index('return native_destroy(ctx);'))
        self.assertIn('!packet||!ctx', block(PROBE, 'static void publish_timing('))

    def test_reconfigure_invalidates_old_auto_clock_even_same_stream(self):
        self.trial('reconfigure')

    def test_destroy_invalidates_matching_owner_only(self):
        self.trial('destroy')

    def test_old_owner_does_not_invalidate_replacement(self):
        self.trial('replace')

    def test_existing_time_line_and_profile_guards_unchanged(self):
        self.trial('freshness')


if __name__ == '__main__':
    unittest.main(argv=[__file__, *REMAINING])
