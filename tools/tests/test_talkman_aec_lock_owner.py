#!/usr/bin/env python3
"""Exercise the exact SOF result-selection and fallback expressions only.

No native exposure/worker/camera operation. Neutral pointer tokens represent
candidate and actually forwarded result ownership; tests preserve every
existing branch for unlocked, held, and native-priority fallback behavior.
"""
import argparse
import pathlib
import subprocess
import tempfile
import unittest

ROOT=pathlib.Path(__file__).resolve().parents[2]
DIR=next((x for x in (ROOT/'camera'/'windows_aec',ROOT/'camera-clark'/'windows_aec') if (x/'aec_live.c').is_file()),None)
REMAINING=[]
if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('source',type=pathlib.Path,nargs='?',default=DIR)
    opts,REMAINING=p.parse_known_args();DIR=opts.source
if DIR is None:raise RuntimeError('missing selected AEC source')
DIR=DIR.resolve();SRC=(DIR/'aec_live.c').read_text();NATIVE=(DIR/'native_controls.c').read_text()


def block(src,marker):
    start=src.index(marker);i=src.index('{',start)+1;depth=1
    while depth:
        depth+=(src[i]=='{')-(src[i]=='}');i+=1
    return src[start:i]


def fixture():
    live=block(SRC,'void talkman_windows_aec_native(')
    start=live.index(' const struct talkman_aec_reply *r=s->have&&');end=live.index('\n',live.index('\n',start)+1)
    selector=live[start:end]
    start=live.index(' unsigned fallback=selected!=2?');end=live.index('\n',start)
    fallback=live[start:end]
    return r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
struct talkman_aec_reply {int id;};
struct ae_state {int have,applied,active,manual;uint64_t received;struct talkman_aec_reply result,held;};
static unsigned choose(const struct ae_state *s,int locked,int selected,int native_metering,int flash,uint64_t now,uint64_t max_age,int *route){
''' + selector + '\n' + fallback + r'''
    *route=(int)fallback;return r?(unsigned)r->id:0u;
}
static unsigned expected_token(int have,int applied,int locked,uint64_t received,uint64_t now,uint64_t age){
    if(locked&&applied)return 2u;
    return have&&received<=now&&now-received<=age?1u:0u;
}
static int expected_route(unsigned token,int selected,int active,int manual,int native_metering,int flash){
    if(selected!=2)return 1;
    if(!active)return 2;
    if(manual)return 3;
    if(native_metering)return 6;
    if(flash)return 4;
    return token?0:5;
}
int main(int argc,char **argv){
    assert(argc==2);int route;
    struct ae_state s={.have=1,.applied=0,.active=1,.received=100,.result={1},.held={2}};
    if(!strcmp(argv[1],"first-latch")){
        /* Nothing held yet: a fresh result must reach the sensor once, so that it can be held.
         * Refusing it would leave the native exposure in control for the whole lock. */
        unsigned token=choose(&s,1,2,0,0,101,20,&route);
        if(token!=1||route){fprintf(stderr,"first locked result returned %u, fallback %d (expected 1,0)\n",token,route);return 1;}
        token=choose(&s,1,2,0,0,121,20,&route);
        if(token||route!=5){fprintf(stderr,"stale locked result returned %u, fallback %d (expected 0,5)\n",token,route);return 1;}
        return 0;
    }
    if(!strcmp(argv[1],"unlocked")){
        for(int have=0;have<2;++have)for(int applied=0;applied<2;++applied){s.have=have;s.applied=applied;
            for(uint64_t now=0;now<160;++now){unsigned want=expected_token(have,applied,0,s.received,now,20);
                assert(choose(&s,0,2,0,0,now,20,&route)==want);assert(route==(want?0:5));}}
        return 0;
    }
    if(!strcmp(argv[1],"prior-held")){
        for(int have=0;have<2;++have){s.have=have;s.applied=1;
            for(uint64_t now=0;now<160;++now){assert(choose(&s,1,2,0,0,now,20,&route)==2);assert(route==0);}}
        return 0;
    }
    if(!strcmp(argv[1],"matrix")){
        unsigned checks=0,failures=0;
        for(int have=0;have<2;++have)for(int applied=0;applied<2;++applied)for(int locked=0;locked<2;++locked)
        for(int selected=0;selected<3;++selected)for(int active=0;active<2;++active)for(int manual=0;manual<2;++manual)
        for(int native=0;native<2;++native)for(int flash=0;flash<2;++flash)for(uint64_t now=95;now<125;++now){
            s.have=have;s.applied=applied;s.active=active;s.manual=manual;
            unsigned want=expected_token(have,applied,locked,s.received,now,20);
            unsigned token=choose(&s,locked,selected,native,flash,now,20,&route);
            if(token!=want||route!=expected_route(want,selected,active,manual,native,flash))++failures;
            ++checks;
        }
        printf("actual AEC lock selector %u cases, failures=%u\n",checks,failures);
        return !!failures;
    }
    return 99;
}
'''


class AECLockOwner(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp=tempfile.TemporaryDirectory();base=pathlib.Path(cls.tmp.name);src=base/'fixture.c';src.write_text(fixture());cls.exe=base/'fixture'
        subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror',str(src),'-o',str(cls.exe)],check=True)
    @classmethod
    def tearDownClass(cls):cls.tmp.cleanup()
    def trial(self,name):
        p=subprocess.run([str(self.exe),name],capture_output=True,text=True,cwd=self.tmp.name)
        if p.stdout:print(p.stdout.strip())
        self.assertEqual(p.returncode,0,p.stderr)
    def test_locked_before_first_applied_latches_fresh_result(self):self.trial('first-latch')
    def test_unlocked_result_freshness_unchanged(self):self.trial('unlocked')
    def test_existing_held_result_unchanged(self):self.trial('prior-held')
    def test_fallback_priorities_and_selector_matrix(self):self.trial('matrix')
    def test_actual_lock_lifecycle_and_worker_publication(self):
        setter=block(NATIVE,'static int set_control(')
        self.assertLess(setter.index('int result=native_set(parameter,out,ctx);'),setter.index('if(tracked)talkman_windows_aec_native('))
        live=block(SRC,'void talkman_windows_aec_native(')
        self.assertIn('(!status&&type!=35&&type!=2)',live)
        self.assertIn('locked=get32(ctx,0x4808)!=0',live)
        self.assertIn('if(s->locked&&!locked)invalidate(s);s->locked=locked;',live)
        self.assertIn('if(!locked)s->applied=0;',live) # existing EV-in-lock policy preserved
        self.assertIn('if(type!=57||!out||get32(out,0xca0)!=1||!selected)',live)
        self.assertIn('unsigned fallback=selected!=2?1:!s->active?2:s->manual?3:native_metering?6:flash?4:!r?5:0;',live)
        after=live.index('if(fallback){')
        self.assertLess(after,live.index('pthread_mutex_unlock(&guard);return;',after))
        output=live.index('memcpy((uint8_t *)out+4,&gain,4);')
        self.assertLess(live.index('pthread_mutex_unlock(&guard);return;',after),output)
        self.assertLess(output,live.index('s->held=*r;s->applied=1;'))
        math=block(SRC,'static void *math_loop(void *unused){')
        self.assertIn('s->epoch==q->epoch&&s->generation==q->generation&&s->active&&!s->manual',math)
        self.assertIn('s->result=r;s->result_lut=lut;s->received=q->queued_us;s->have=1;',math)
        self.assertNotIn('s->applied=1',math)
        self.assertIn('s->pending=s->have=s->applied=0;',block(SRC,'static void invalidate('))

if __name__=='__main__':unittest.main(argv=[__file__,*REMAINING])
