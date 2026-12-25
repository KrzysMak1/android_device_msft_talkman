#!/usr/bin/env python3
"""Actual AF measurement attach function with neutral cache and concurrent wake.

No MCT callback, native BF producer, worker, lens or device execution. A
controlled condition-wait fixture makes the actual epoch-change path
reproducible, with genuine cache structs/helpers and real pthread locking.
"""
import argparse
import pathlib
import subprocess
import tempfile
import unittest

ROOT=pathlib.Path(__file__).resolve().parents[2]
DIR=next((x for x in (ROOT/'camera'/'windows_af',ROOT/'camera-clark'/'windows_af') if (x/'af_measure_event.h').is_file()),None)
REMAINING=[]
if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('source',type=pathlib.Path,nargs='?',default=DIR)
    opts,REMAINING=p.parse_known_args();DIR=opts.source
if DIR is None:raise RuntimeError('missing selected AF source')
DIR=DIR.resolve()
SRC=(DIR/'af_measure_event.h').read_text()
LIVE=(DIR/'af_live_bridge.c').read_text()


def block(src,marker):
    start=src.index(marker);i=src.index('{',start)+1;depth=1
    while depth:
        depth+=(src[i]=='{')-(src[i]=='}');i+=1
    return src[start:i]


def fixture():
    return r'''
#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "af_measure_cache.h"
#include "af_rgb_cache.h"
#define LOG(...) do { if(0) fprintf(stderr,__VA_ARGS__); } while(0)
static struct af_live {struct af_rgb_request *rgb_wire;unsigned rgb_reports;} slots[4];
static struct af_measure_port {void *port;unsigned epoch;struct af_measure_cache measured;struct af_rgb_cache rgb;} measure_ports[4];
static pthread_mutex_t measure_guard=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t measure_ready;
static int measure_cond_ok;
static int af_native_modes_requested(void){return 0;}
static uint64_t now_us(void){struct timespec t;assert(!clock_gettime(CLOCK_MONOTONIC,&t));return (uint64_t)t.tv_sec*1000000u+(uint64_t)t.tv_nsec/1000u;}
static int test_mode,wait_started,wait_count;
static int test_wait(pthread_cond_t *cond,pthread_mutex_t *guard,const struct timespec *deadline){
    ++wait_count;
    if(test_mode){
        __atomic_store_n(&wait_started,1,__ATOMIC_RELEASE);
        /* Deterministic scheduling of the neutral signal thread. This is a
         * real condition wait; only its timeout is omitted in scripted wake
         * cases. The separate timeout case executes the real timed wait. */
        return pthread_cond_wait(cond,guard);
    }
    return pthread_cond_timedwait(cond,guard,deadline);
}
#define pthread_cond_timedwait test_wait
''' + block(SRC,'static int af_measure_attach_hist(') + r'''
#undef pthread_cond_timedwait
static const uint32_t identity=0x10001,frame=42;
static struct af_measure_port *m=&measure_ports[0];
static struct af_live *s=&slots[0];
static struct af_rgb_request wire;
static void ready_data(void){
    uint64_t now=now_us();
    m->measured.frames[0].frame=frame;m->measured.frames[0].identity=identity;
    m->measured.frames[0].received=now;m->measured.frames[0].histogram.response_red=310;
    m->rgb.frames[0].frame=frame;m->rgb.frames[0].identity=identity;m->rgb.frames[0].received_us=now;
}
static void *signal_thread(void *unused){
    (void)unused;
    while(!__atomic_load_n(&wait_started,__ATOMIC_ACQUIRE))sched_yield();
    pthread_mutex_lock(&measure_guard);
    if(test_mode==1){
        /* Same reset operations/epoch update as the actual stream event,
         * with neutral identity only; no native callback is constructed. */
        af_measure_clear(&m->measured,identity);af_rgb_clear(&m->rgb,identity);++m->epoch;
    } else ready_data();
    pthread_cond_broadcast(&measure_ready);pthread_mutex_unlock(&measure_guard);return NULL;
}
int main(int argc,char **argv){
    assert(argc==2);pthread_condattr_t a;assert(!pthread_condattr_init(&a));
    assert(!pthread_condattr_setclock(&a,CLOCK_MONOTONIC));assert(!pthread_cond_init(&measure_ready,&a));pthread_condattr_destroy(&a);measure_cond_ok=1;
    m->port=m;m->epoch=1;af_measure_clear(&m->measured,identity);af_rgb_clear(&m->rgb,identity);
    struct af_request q={.frame=frame,.flags=8u};
    pthread_t thread;int threaded=0,expected=0;
    if(!strcmp(argv[1],"changed-single")){
        test_mode=1;expected=-1;threaded=1;m->measured.wb_received=now_us();
    }else if(!strcmp(argv[1],"changed-rgb")){
        test_mode=1;expected=-1;threaded=1;s->rgb_wire=&wire;wire.rgb.frame=21;
    }else if(!strcmp(argv[1],"arrived")){
        test_mode=2;expected=1;threaded=1;s->rgb_wire=&wire;m->measured.wb_received=now_us();
    }else if(!strcmp(argv[1],"ready")){
        expected=1;s->rgb_wire=&wire;ready_data();
    }else if(!strcmp(argv[1],"timeout")){
        m->measured.wb_received=now_us();
    }else if(strcmp(argv[1],"absent"))return 98;
    if(threaded)assert(!pthread_create(&thread,NULL,signal_thread,NULL));
    int got=af_measure_attach_hist(s,&q);
    if(threaded)assert(!pthread_join(thread,NULL));
    if(got!=expected){fprintf(stderr,"returned %d expected %d; epoch=%u\n",got,expected,m->epoch);return 1;}
    if(test_mode==1){assert(m->epoch==2);assert(q.flags==8u);assert(!s->rgb_wire||wire.rgb.frame==0);}
    if(got==1){assert((q.flags&32u)!=0&&q.histogram.response_red==310);assert(wire.rgb.frame==frame);}
    else assert(q.flags==8u);
    if(threaded||!strcmp(argv[1],"timeout"))assert(wait_count>0);
    else assert(wait_count==0);
    return 0;
}
'''


class AFMeasureEpoch(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp=tempfile.TemporaryDirectory();base=pathlib.Path(cls.tmp.name);src=base/'fixture.c';src.write_text(fixture());cls.exe=base/'fixture'
        subprocess.run(['cc','-std=c11','-pthread','-Wall','-Wextra','-Werror','-Wno-unused-function','-I',str(DIR),str(src),'-o',str(cls.exe)],check=True)
    @classmethod
    def tearDownClass(cls):cls.tmp.cleanup()
    def trial(self,name):
        p=subprocess.run([str(self.exe),name],capture_output=True,text=True,cwd=self.tmp.name,timeout=4)
        self.assertEqual(p.returncode,0,p.stderr)
    def test_epoch_interruption_does_not_pass_old_single_af_stats(self):self.trial('changed-single')
    def test_epoch_interruption_does_not_pass_old_rgb_stats(self):self.trial('changed-rgb')
    def test_same_epoch_auxiliary_arrival_still_attaches(self):self.trial('arrived')
    def test_already_available_auxiliary_still_attaches(self):self.trial('ready')
    def test_matching_epoch_timeout_remains_no_auxiliary(self):self.trial('timeout')
    def test_no_auxiliary_or_wait_remains_optional(self):self.trial('absent')
    def test_actual_event_and_caller_guard_order(self):
        event=block(SRC,'static int af_measure_event(void *port,void *event) {')
        self.assertIn('if(!event||get32(event,8)!=1)',event)
        self.assertIn('kind==1&&(type==1||type==2)',event)
        self.assertIn('if(priv&&(get32(priv,0)&0xffff0000u)==(identity&0xffff0000u))',event)
        self.assertIn('af_measure_clear(&m->measured,identity);af_rgb_clear(&m->rgb,identity);',event)
        self.assertIn('++m->epoch;',event)
        self.assertLess(event.index('pthread_mutex_lock(&measure_guard)'),event.index('++m->epoch;'))
        self.assertLess(event.index('++m->epoch;'),event.index('pthread_cond_broadcast(&measure_ready)'))
        caller=block(LIVE,'void talkman_af_process_live(')
        decline='if(af_measure_attach_hist(s,&q)<0){pthread_mutex_unlock(&guard);return;}'
        self.assertIn(decline,caller)
        self.assertLess(caller.index('pthread_mutex_lock(&guard)'),caller.index(decline))
        self.assertLess(caller.index(decline),caller.index('exchange(s,&q,&r)'))
        self.assertLess(caller.index(decline),caller.index('move(s,&r,frame)'))

if __name__=='__main__':unittest.main(argv=[__file__,*REMAINING])
