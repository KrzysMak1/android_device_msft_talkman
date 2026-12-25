#!/usr/bin/env python3
"""Actual BLC pre-math eligibility, no sockets, math worker or camera.

Compile just the real local request guard with genuine protocol structs on
neutral scalar fields. Full client object compilation is compile-only.
"""
from hashlib import sha1
from pathlib import Path
import subprocess
import tempfile
import unittest
from test_talkman_color_original_decline import prior_blc_client

ROOT=Path(__file__).resolve().parents[2]
LSC=ROOT/'camera-clark/windows_lsc'
if not (LSC/'lsc_client.c').is_file():
    LSC=ROOT/'camera/windows_lsc'
RAW_CLIENT=(LSC/'lsc_client.c').read_text()
CLIENT=prior_blc_client(RAW_CLIENT)
WORKER=(LSC/'native_lsc_worker.c').read_text()
FULL=(LSC/'full_wb_worker.c').read_text()
BRIDGE=(LSC/'linear_isp_bridge.c').read_text()
GUARD=(' if(sensor>1||!input||!output||input->analog_q8<256||input->analog_q8>65535||\n'
       '    input->digital_q8<256||input->digital_q8>65535||input->reserved)return -1;\n')
OLD_PINS={'3897e0190866c91fb16ba0455a888e27b219f613',
          '3c87aa36c22130f7e83040bd24f961c679e6149a'}
QUERY=CLIENT.split('int talkman_linear_query(unsigned sensor,const struct linear_request *input,struct linear_reply *output){\n',1)[1]
PREFIX=QUERY.split(' if(exchange(sensor,input,LINEAR_MAGIC,output,sizeof(*output)))return -1;\n',1)[0]


def blob(data):
    if isinstance(data,str): data=data.encode()
    return sha1(b'blob '+str(len(data)).encode()+b'\0'+data).hexdigest()


HARNESS=r'''#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "lsc_protocol.h"
static int guarded(unsigned sensor,const struct linear_request *input,struct linear_reply *output){
ACTUAL_GUARD
 /* Exchange's already-existing initial safety checks, not a mock backend. */
 if(sensor>1||!input||!output)return -1;
 return 0;
}
int main(void){
 const uint32_t values[]={0,1,255,256,257,511,2048,65534,65535,65536,UINT32_MAX};
 const uint32_t reserved[]={0,1,UINT32_MAX};
 const uint32_t magics[]={LINEAR_MAGIC,0,UINT32_MAX};
 const unsigned sensors[]={0,1,2,UINT32_MAX};
 struct linear_reply output={0};
 struct linear_request q={0};
 unsigned tests=0,failures=0;
 for(unsigned s=0;s<sizeof(sensors)/sizeof(*sensors);++s)
  for(unsigned a=0;a<sizeof(values)/sizeof(*values);++a)
   for(unsigned d=0;d<sizeof(values)/sizeof(*values);++d)
    for(unsigned r=0;r<sizeof(reserved)/sizeof(*reserved);++r)
     for(unsigned m=0;m<sizeof(magics)/sizeof(*magics);++m)
      for(unsigned null_in=0;null_in<2;++null_in)for(unsigned null_out=0;null_out<2;++null_out){
       q=(struct linear_request){magics[m],UINT32_MAX,values[a],values[d],reserved[r]};
       /* Independent oracle: the magic intentionally gets rewritten on real
        * exchange; valid 8.8 AG/DG in exactly the worker's precondition. */
       const int expected=(!null_in&&!null_out&&sensors[s]<=1&&reserved[r]==0&&
          values[a]>=0x100u&&values[a]<=0xffffu&&values[d]>=0x100u&&values[d]<=0xffffu)?0:-1;
       const int found=guarded(sensors[s],null_in?NULL:&q,null_out?NULL:&output);
       ++tests;if(found!=expected)++failures;
      }
 printf("Actual BLC local boundary cases: %u, failures=%u\n",tests,failures);
 return failures?1:0;
}
'''


class BLCPrevalidation(unittest.TestCase):
    def test_exact_only_production_guard_change(self):
        self.assertEqual(RAW_CLIENT.count(GUARD),1)
        self.assertEqual(PREFIX,GUARD)
        self.assertEqual(CLIENT.count(GUARD),1)
        old=CLIENT.replace(GUARD,'',1)
        self.assertIn(blob(old),OLD_PINS)
        if 'const ssize_t sent=send(' in CLIENT:
            self.assertEqual(blob(old),'3c87aa36c22130f7e83040bd24f961c679e6149a')
            self.assertIn('if(cached&&!attempt&&(!temporal||sent<0))',CLIENT)
        else:
            self.assertEqual(blob(old),'3897e0190866c91fb16ba0455a888e27b219f613')
            self.assertIn('if(cached&&!attempt){close(descriptor);descriptor=-1;continue;}',CLIENT)

    def test_real_worker_pre_math_rejection_and_existing_fallback(self):
        self.assertEqual(blob(WORKER),'6c2bba5ff8ea7bca6b7ed450b1738c3a665e7852')
        self.assertEqual(blob(FULL),'3bcf84b3e034b2c9cfb8d47784f21a7263b08dfa')
        self.assertEqual(blob(BRIDGE),'105be82f88499e4dcc84d3ded20636e8f3ed1291')
        linear=WORKER.split('static int calculate_linear(',1)[1].split('int main(',1)[0]
        expected=(' if(request->magic!=LINEAR_MAGIC||request->analog_q8<256||request->analog_q8>65535||\n'
                  '    request->digital_q8<256||request->digital_q8>65535||request->reserved)return 1;')
        self.assertIn(expected,linear)
        self.assertLess(linear.index(expected),linear.index('if(FN('))
        actual=FULL.split('} else if(request.magic==LINEAR_MAGIC) {',1)[1].split('} else {',1)[0]
        self.assertIn('struct linear_reply reply={.magic=LINEAR_MAGIC,.sequence=request.sequence};',actual)
        self.assertIn('reply.status=(uint32_t)calculate_linear(&linear,&reply);',actual)
        self.assertIn('if(send(peers[i].fd,&reply,sizeof(reply),MSG_NOSIGNAL)!=sizeof(reply)){close(peers[i].fd);peers[i].fd=-1;}',actual)
        self.assertIn('const int query=talkman_linear_query((unsigned)sensor,&q,&r);\n if(query){',BRIDGE)
        failure=BRIDGE.split('const int query=talkman_linear_query((unsigned)sensor,&q,&r);\n if(query){',1)[1].split('const uint32_t curve_hash',1)[0]
        self.assertIn('return original(private_state,native);',failure)
        self.assertIn('int status=original(private_state,r.curves);',BRIDGE)

    def test_actual_wire_peer_status_and_valid_transport_preserved(self):
        self.assertEqual(blob((LSC/'lsc_protocol.h').read_bytes()),'54f7a700226c58e232722052d2c364e4bb09bcac')
        self.assertEqual(blob((LSC/'lsc_client.h').read_bytes()),'437626020d3c3dbfbf6f64606d22a1d4965e5808')
        self.assertIn('if(sensor>1||!input||!output||(input_bytes!=20&&',CLIENT)
        self.assertIn('const unsigned slot=sensor+(temporal?4u:(magic==COLOR_SRGB_VIEW_MAGIC||magic==COLOR_SRGB_STILL_MAGIC)?2u:0u);',CLIENT)
        self.assertIn('if(!cached&&now.tv_sec<retry_after)goto done;',CLIENT)
        self.assertIn('request[0]=magic;request[1]=++sequence;',CLIENT)
        self.assertIn('header[0]!=magic||header[1]!=sequence||header[2])goto failed;',CLIENT)
        self.assertIn('descriptor=-1;retry_after=now.tv_sec+5;',CLIENT)
        self.assertIn('if(getsockopt(descriptor,SOL_SOCKET,SO_PEERCRED,&peer,&size)||peer.uid!=1006)goto failed;',CLIENT)
        self.assertIn('if(exchange(sensor,input,LINEAR_MAGIC,output,sizeof(*output)))return -1;',CLIENT)
        self.assertIn('if(output->black[c]>=1023||p->padding)return -1;',QUERY)
        self.assertIn('if(p->base[i]>4095||!isfinite(p->delta[i])||p->delta[i]<0||p->delta[i]>=512)return -1;',QUERY)

    def test_actual_compiled_neutral_guard(self):
        with tempfile.TemporaryDirectory(prefix='talkman-blc-guard-') as name:
            source=Path(name)/'blc.c';binary=Path(name)/'blc'
            source.write_text(HARNESS.replace('ACTUAL_GUARD',PREFIX))
            subprocess.run(['gcc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=undefined',
                            '-I',str(LSC),str(source),'-o',str(binary)],check=True)
            result=subprocess.run([str(binary)],capture_output=True,text=True)
            print(result.stdout.strip())
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertIn('failures=0',result.stdout)

    def test_actual_client_compiles_only(self):
        with tempfile.TemporaryDirectory(prefix='talkman-blc-client-object-') as name:
            output=Path(name)/'lsc_client.o'
            subprocess.run(['gcc','-std=gnu11','-Os','-Wall','-Wextra','-Werror','-fvisibility=hidden','-c',
                            str(LSC/'lsc_client.c'),'-o',str(output)],check=True)
            self.assertEqual(output.read_bytes()[:4],b'\x7fELF')

if __name__=='__main__':
    unittest.main()
