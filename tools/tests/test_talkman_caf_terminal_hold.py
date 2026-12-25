#!/usr/bin/env python3
"""Neutral AF state-machine regression: exact publish_result and repeat status.

No native worker, lens, MCT or frame/optical processing. The fake publish
sink only records the real selected AF status for comparison.
"""
import argparse
import pathlib
import subprocess
import tempfile
import unittest

ROOT=pathlib.Path(__file__).resolve().parents[2]
DIR=next((x for x in (ROOT/'camera'/'windows_af',ROOT/'camera-clark'/'windows_af') if (x/'af_live_bridge.c').is_file()),None)
REMAINING=[]
if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('source',type=pathlib.Path,nargs='?',default=DIR)
    opts,REMAINING=p.parse_known_args();DIR=opts.source
if DIR is None:raise RuntimeError('missing selected AF source')
SRC=(DIR/'af_live_bridge.c').read_text()


def block(src,marker):
    start=src.index(marker);i=src.index('{',start)+1;depth=1
    while depth:
        depth+=(src[i]=='{')-(src[i]=='}');i+=1
    return src[start:i]


def fixture():
    caller=block(SRC,'void talkman_af_process_live(')
    start=caller.index('uint32_t status=',caller.index('if(s->phase==3)'))
    repeat=caller[start:caller.index(';',start)+1]
    return r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define LOG(...) do{if(0)fprintf(stderr,__VA_ARGS__);}while(0)
struct af_live {
 int caf,caf_locked,native_modes,phase;uint64_t deadline;
 uint32_t caf_terminal,last_status,physical;struct {uint32_t generation;} geometry;
};
static void publish(struct af_live *s,void *out,int status){(void)s;*(int *)out=status;}
''' + block(SRC,'static void publish_result(') + r'''
static uint32_t repeated(struct af_live *s){
''' + repeat + r'''
 return status;
}
static int monitor(int terminal){
 struct af_live s={.caf=1,.phase=1,.last_status=UINT32_MAX};int out=-1,want=terminal==4?1:2;
 publish_result(&s,&out,10,(uint32_t)terminal);assert(out==want&&s.phase==1&&s.caf_terminal==(uint32_t)terminal);
 publish_result(&s,&out,11,6);assert(out==want&&s.phase==1&&s.last_status==6);
 s.caf_locked=1; /* caller's existing lock trigger */
 publish_result(&s,&out,12,6);assert(out==want&&s.phase==3&&s.caf_terminal==(uint32_t)terminal);
 for(unsigned i=0;i<10;++i){uint32_t got=repeated(&s);if(got!=(uint32_t)want){fprintf(stderr,"monitor terminal %d initial=%d repeat=%u expected=%d\n",terminal,out,got,want);return 1;}}
 return 0;
}
int main(int argc,char **argv){
 assert(argc==2);int out=-1;
 if(!strcmp(argv[1],"focus-monitor"))return monitor(4);
 if(!strcmp(argv[1],"fail-monitor"))return monitor(5);
 if(!strcmp(argv[1],"direct")){
  for(uint32_t terminal=4;terminal<=5;++terminal){struct af_live s={.caf=1,.caf_locked=1,.phase=1,.last_status=UINT32_MAX};
   publish_result(&s,&out,9,terminal);assert(s.phase==3&&s.caf_terminal==terminal&&out==(terminal==4?1:2));assert(repeated(&s)==(uint32_t)out);}
  return 0;
 }
 if(!strcmp(argv[1],"single")){
  for(uint32_t terminal=4;terminal<=5;++terminal){struct af_live s={.caf=0,.phase=1,.last_status=UINT32_MAX,.caf_terminal=terminal==4?5:4,.deadline=100};
   publish_result(&s,&out,9,terminal);assert(s.phase==3&&s.deadline==0&&out==(terminal==4?1:2));assert(repeated(&s)==(uint32_t)out);}
  return 0;
 }
 if(!strcmp(argv[1],"new-session")){
  /* A fresh CAF session starts with terminal0 in the verified begin path. */
  struct af_live s={.caf=1,.caf_locked=1,.phase=1,.last_status=UINT32_MAX};
  publish_result(&s,&out,9,6);assert(out==3&&s.phase==1&&s.caf_terminal==0&&s.last_status==6);
  publish_result(&s,&out,10,4);assert(out==1&&s.phase==3&&s.caf_terminal==4&&repeated(&s)==1);
  return 0;
 }
 if(!strcmp(argv[1],"unlocked")){
  struct af_live s={.caf=1,.native_modes=1,.phase=1,.last_status=UINT32_MAX};
  publish_result(&s,&out,9,4);publish_result(&s,&out,10,6);assert(out==1&&s.phase==1&&s.last_status==6);
  publish_result(&s,&out,11,1);assert(out==3&&s.phase==1&&s.last_status==1&&s.caf_terminal==4);
  return 0;
 }
 return 99;
}
'''


class CAFTerminal(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp=tempfile.TemporaryDirectory();base=pathlib.Path(cls.tmp.name);src=base/'fixture.c';src.write_text(fixture());cls.exe=base/'fixture'
        subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror',str(src),'-o',str(cls.exe)],check=True)
    @classmethod
    def tearDownClass(cls):cls.tmp.cleanup()
    def trial(self,name):
        p=subprocess.run([str(self.exe),name],capture_output=True,text=True,cwd=self.tmp.name)
        self.assertEqual(p.returncode,0,p.stderr)
    def test_locked_monitor_keeps_existing_focus(self):self.trial('focus-monitor')
    def test_locked_monitor_keeps_real_failure(self):self.trial('fail-monitor')
    def test_direct_terminal_under_lock_unchanged(self):self.trial('direct')
    def test_single_af_terminal_unchanged(self):self.trial('single')
    def test_fresh_no_terminal_caf_cannot_hold_monitor(self):self.trial('new-session')
    def test_unlocked_caf_monitor_and_retrigger_unchanged(self):self.trial('unlocked')
    def test_actual_lifetime_and_repeat_path(self):
        self.assertIn('caf_terminal is the last original',SRC)
        begin=block(SRC,'static int begin(')
        self.assertIn('s->caf=caf;s->caf_locked=0;s->caf_terminal=0;',begin)
        restore=block(SRC,'static void restore(')
        self.assertIn('s->caf=0;s->caf_locked=0;s->caf_terminal=0;',restore)
        caller=block(SRC,'void talkman_af_process_live(')
        publish=block(SRC,'static void publish_result(')
        setter=block(SRC,'int talkman_af_set(')
        self.assertIn('if(state==4||state==5)s->caf_terminal=state;',publish)
        self.assertIn('if(s->caf_locked&&(state==4||state==5||(state==6&&s->caf_terminal)))',publish)
        self.assertIn('if(!s->pending_terminal&&(state==4||state==5))s->pending_terminal=state;',caller)
        self.assertIn('s->caf_terminal=s->pending_terminal;s->pending_terminal=0;',caller)
        repeated=block(caller,'if(s->phase==3)')
        self.assertIn('pack(s->object,out);',repeated)
        self.assertNotIn('publish_result(',repeated);self.assertNotIn('move(',repeated);self.assertNotIn('exchange(',repeated)
        self.assertIn('if(!lock&&s->phase==3){s->phase=1;s->deadline=now_us()+6000000u;s->last_status=~0u;}',setter)
        self.assertIn('s->caf_locked=lock;',setter)

if __name__=='__main__':unittest.main(argv=[__file__,*REMAINING])
