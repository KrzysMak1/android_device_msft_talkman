"""Source-built AWB applied v1 history generation contract (19.1 / 24).

Compile the verbatim actual v1 selection loop, its existing mode helpers and
word reader on neutral synthetic history records. Actual public reply headers
are used; no camera/Android stubs, native math, socket or hardware execution.
"""
from hashlib import sha1
from pathlib import Path
import os
import subprocess
import tempfile
import unittest
from test_talkman_lsc_awb_register import prior_lsc_awb_register
from test_talkman_front_lsc_total_gain import prior_front_lsc_gain
from test_talkman_r02_gamma_source import prior_r02_bridge
from test_talkman_color_original_decline import prior_blc_client

ROOT=Path(__file__).resolve().parents[2]
FAMILY=ROOT/'camera-clark'
if not (FAMILY/'windows_awb/windows_awb_bridge.c').is_file():
    FAMILY=ROOT/'camera'
AWB=FAMILY/'windows_awb'
SOURCE=(AWB/'windows_awb_bridge.c').read_text()
V1=SOURCE.split('int talkman_awb_applied_v1(',1)[1].split('/* Explicit source-frame matching',1)[0]
NEW='   if(entry->epoch!=s->epoch||entry->ae_generation!=s->ae_generation)continue;\n'
PIN='8049883fd9d154ff0da403364a78cdb49eb44794'

def blob(b):
    return sha1(f'blob {len(b)}\0'.encode()+b).hexdigest()

def ordered(source,*clauses):
    end=0
    for clause in clauses:
        at=source.find(clause,end)
        assert at>=0, f'missing/out-of-order: {clause}'
        end=at+len(clause)

HARNESS=r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "awb_protocol.h"
/* Existing compact inline style in the unchanged header triggers GCC's
 * indentation warning; leave that source intact for this host-only test. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmisleading-indentation"
#include "applied_wb.h"
#pragma GCC diagnostic pop

/* Neutral scalar history only; the verbatim selection below uses these
 * fields. No live port, mutex, property, dlopen or native worker invoked. */
struct applied_entry {
    struct talkman_awb_reply value;
    uint64_t time, epoch, ae_generation;
};
struct awb_port {
    int port,profile,active,flash,flash_result,wb_mode;
    uint32_t session,kelvin;
    uint64_t epoch,ae_generation;
    struct applied_entry history[32];
    unsigned history_cursor,history_count;
};
static struct awb_port ports[8];
WORD_READ
MODE_HELPERS

static int actual_select(uint64_t now,unsigned profile,uint32_t session,
    const float gains[3],uint32_t cct,struct talkman_applied_wb *out)
{
    struct talkman_applied_wb found={0};unsigned matches=0;
ACTUAL_LOOP
    if(matches!=1)return 2;
    *out=found;
    return 0;
}

static unsigned checks;
static const uint64_t now=1000000;
static const float rgb[3]={1.f,1.5f,2.f};
static void check(int ok,const char *label) {
    ++checks;
    if(!ok){fprintf(stderr,"AWB generation contract failed: %s (#%u)\n",label,checks);exit(1);}
}
static void put32(uint8_t *p,unsigned k,uint32_t v){memcpy(p+k,&v,4);}
static void reset(void) {
    memset(ports,0,sizeof(ports));
    ports[0]=(struct awb_port){.port=1,.profile=0,.active=1,.session=0x10000,.epoch=13,.ae_generation=27,.wb_mode=0,.kelvin=0};
}
static struct applied_entry record(uint32_t frame,uint64_t time,uint64_t epoch,uint64_t generation,int good,uint32_t cct) {
    struct applied_entry e={.value={.frame=frame},.time=time,.epoch=epoch,.ae_generation=generation};
    put32(e.value.original_output,24,cct);
    put32(e.value.original_output,44,good?256:300);
    put32(e.value.original_output,48,384);
    put32(e.value.original_output,52,512);
    e.value.original_output[98]=(uint8_t)frame;
    return e;
}
static void push(struct awb_port *p,struct applied_entry e) {
    p->history[p->history_cursor]=e;
    p->history_cursor=(p->history_cursor+1)%32;
    if(p->history_count<32)p->history_count++;
}
static void expect(int good,uint32_t frame,unsigned profile,uint32_t session,uint32_t cct,const char *label) {
    struct talkman_applied_wb out;
    memset(&out,0xCC,sizeof(out));
    int status=actual_select(now,profile,session,rgb,cct,&out);
    check(status==(good?0:2),label);
    if(good) {
        check(out.version==1&&out.frame==frame&&out.original_output[98]==(uint8_t)frame,"forwarded exact sample");
        check(word(out.original_output,24)==cct,"preserve CCT");
    } else {
        for(unsigned i=0;i<sizeof(out);i++)check(((uint8_t *)&out)[i]==0xCC,"unchanged output on miss");
    }
}
int main(void) {
    /* Real op53 boundary: old publication remains in ring, current gen advances. */
    reset();
    push(&ports[0],record(1,now-1,13,27,1,5000));
    expect(1,1,0,0x10000,5000,"before AE transition");
    ports[0].ae_generation++;
    expect(0,0,0,0x10000,5000,"reject old AE domain after control switch");
    push(&ports[0],record(2,now,13,28,1,5000));
    expect(1,2,0,0x10000,5000,"actual new forwarding restores eligible history");

    /* Enumerate old age/Kelvin/mode/visible/frame checks plus epoch and gen. */
    const uint64_t times[]={0,now,now-250000,now-250001,now+1};
    const int nativeModes[]={0,2,3,5,6,9,10,1,8};
    for(unsigned m=0;m<sizeof(nativeModes)/sizeof(nativeModes[0]);++m)
        for(unsigned t=0;t<sizeof(times)/sizeof(times[0]);++t)
            for(unsigned ep=0;ep<3;++ep)for(unsigned gen=0;gen<3;++gen)
                for(unsigned valid=0;valid<2;++valid)for(unsigned frame=0;frame<2;++frame)
                    for(unsigned c=0;c<2;++c) {
                        reset();
                        int mode=nativeModes[m];
                        ports[0].wb_mode=mode;
                        ports[0].kelvin=5000;
                        uint32_t cct=c?5000:6000;
                        push(&ports[0],record(frame,times[t],12+ep,26+gen,valid,cct));
                        int supported=m<=6;
                        int age=(t==1||t==2)||((mode==9||mode==10)&&t==3&&c);
                        int ok=supported&&age&&ep==1&&gen==1&&valid&&frame&&c;
                        expect(ok,frame,0,0x10000,5000,"exact epoch/gen and preexisting age/Kelvin/mode/color/frame");
                    }

    /* Old generation doesn't become eligible through indefinite same-Kelvin. */
    reset();ports[0].wb_mode=9;ports[0].kelvin=5000;
    push(&ports[0],record(6,1,13,27,1,5000));
    expect(1,6,0,0,5000,"old same-generation Kelvin exception");
    ports[0].ae_generation++;
    expect(0,0,0,0,5000,"old-generation Kelvin exception denied");
    push(&ports[0],record(7,now,13,28,1,5000));
    expect(1,7,0,0,5000,"actual republished manual Kelvin eligible");

    /* Preserve prior port/session/active/flash semantics, no new lock gate. */
    for(unsigned present=0;present<2;++present)for(unsigned active=0;active<2;++active)
      for(unsigned flash=0;flash<2;++flash)for(unsigned flash_result=0;flash_result<2;++flash_result)
        for(unsigned profile=0;profile<2;++profile)for(unsigned requested=0;requested<3;++requested) {
            reset();ports[0].port=present;ports[0].active=active;
            ports[0].flash=flash;ports[0].flash_result=flash_result;ports[0].profile=profile;
            push(&ports[0],record(8,now,13,27,1,5000));
            uint32_t session=requested==0?0:requested==1?0x10042:0x20000;
            expect(present&&active&&(!flash||flash_result)&&!profile&&requested!=2,
                8,0,session,5000,"unchanged port/profile/session/flash filter");
        }

    /* Existing newest compatible search and wrapping cursor preserved. */
    for(unsigned cursor=0;cursor<32;++cursor) {
        reset();ports[0].history_cursor=cursor;
        push(&ports[0],record(10,now-5,13,27,1,5000)); /* old visible-compatible */
        push(&ports[0],record(11,now-4,13,27,1,5000));
        push(&ports[0],record(12,now-2,13,27,0,5000)); /* newest wrong visible */
        expect(1,11,0,0,5000,"newest existing compatible");
        ports[0].ae_generation=28;
        push(&ports[0],record(13,now-1,13,28,1,5000));
        push(&ports[0],record(14,now,13,27,1,5000)); /* newer stale gen */
        expect(1,13,0,0,5000,"skip stale newest; keep current compatible");
    }
    reset();
    push(&ports[0],record(20,now,13,27,1,5000));
    ports[1]=ports[0];
    expect(0,0,0,0,5000,"two compatible current ports ambiguous");
    ports[1].ae_generation++;
    expect(1,20,0,0,5000,"stale second port not ambiguous");
    ports[0].ae_generation++;
    expect(0,0,0,0,5000,"no compatible current port");
    push(&ports[1],record(21,now,13,28,1,5000));
    expect(1,21,0,0,5000,"new actual forward from second port");

    printf("Actual C AWB v1 selection checks PASS: %u\n",checks);
    return 0;
}
'''

class TalkmanAWBGeneration(unittest.TestCase):
    def test_exact_common_source_inverse_and_single_path(self):
        self.assertEqual(SOURCE.count(NEW),1)
        self.assertEqual(V1.count(NEW),1)
        self.assertEqual(blob(prior_r02_bridge(SOURCE).replace(NEW,'',1).encode()),PIN)
        ordered(V1,'pthread_mutex_lock(&guard);','for(unsigned n=0;n<s->history_count;++n)',
                NEW.strip(),'if(!entry->time||now<entry->time','if(!match)continue;',
                'memcpy(found.original_output,r->original_output,sizeof(found.original_output));++matches;break;',
                'pthread_mutex_unlock(&guard);if(matches!=1)return 2;*out=found;')
    def test_real_generation_and_republication_invariants(self):
        control=SOURCE.split('static void ae_control(',1)[1].split('/* Only a current-session',1)[0]
        self.assertIn('if(s->ae_manual==manual)return;',control)
        self.assertIn('++s->ae_generation;s->pending=0;s->result_time=0;',control)
        self.assertNotIn('history_count',control)
        self.assertIn('s->epoch=++next_epoch;s->pending=0;s->history_count=s->history_cursor=0;',SOURCE)
        self.assertEqual(SOURCE.count('.epoch=s->epoch,.ae_generation=s->ae_generation};s->history_cursor='),2)
        ordered(SOURCE.split('static void note_manual_publication(',1)[1],
                'selected_windows_mode(s)!=6','if(!s->result_time','s->applied=*r;s->applied_time=now;',
                '.epoch=s->epoch,.ae_generation=s->ae_generation};s->history_cursor=')
        ordered(SOURCE.split('if(kind==2&&direction==0&&type==12&&selected==1',1)[1],
                'if(s->locked){if(s->hold_valid)r=&s->hold;}',
                'talkman_register_program_matches','r=&s->transition;',
                'memcpy((uint8_t *)data+8,gains,sizeof(gains));',
                '.epoch=s->epoch,.ae_generation=s->ae_generation};s->history_cursor=')
        self.assertIn('entry->epoch!=s->epoch||entry->ae_generation!=s->ae_generation||',SOURCE.split('int talkman_awb_applied_full_v1(',1)[1])
    def test_exact_selected_consumers_and_fallbacks_unchanged(self):
        expected={
          'windows_awb/applied_wb.h':'e7fe868b53db3a3bd12d5a0423f3fa5c704187ce',
          'windows_awb/awb_protocol.h':'dadba589a268434219bdd3b72894a7084f8faa75',
          'windows_awb/Android.mk':'d0a66310cae54961243fecc91d08428fdbda0f6e',
          'windows_lsc/lsc_client.c':'3897e0190866c91fb16ba0455a888e27b219f613',
          'windows_lsc/lsc_isp_bridge.c':'5d5043532bcac7715ba388834198c9d85bc6327f',
          'windows_lsc/full_wb_worker.c':'3bcf84b3e034b2c9cfb8d47784f21a7263b08dfa',
          'windows_lsc/Android.mk':'05321f7040d33ed5f12025be1f1a7b1a520e0278',
          'windows_color/windows_color_bridge.c':'12ac399116d12f057f53fd86076f06d01bce9277',
          'windows_color/Android.mk':'fcb0fb261e9cb28a90a1a44ffbd0744a50d93aca'}
        for path,pin in expected.items():
            data=(FAMILY/path).read_bytes()
            if path=='windows_lsc/lsc_client.c':
                data=prior_blc_client(data)
            if path=='windows_lsc/lsc_client.c' and blob(data)=='274c65811427aa5c1b5453f575d21f9d40fc0c05':
                # Preserve the accepted temporal client before its own exact inverse.
                guard=(b' if(sensor>1||!input||!output||input->analog_q8<256||input->analog_q8>65535||\n'
                       b'    input->digital_q8<256||input->digital_q8>65535||input->reserved)return -1;\n')
                self.assertEqual(data.count(guard),1,path)
                data=data.replace(guard,b'',1)
                self.assertEqual(blob(data),'3c87aa36c22130f7e83040bd24f961c679e6149a',path)
            if path=='windows_lsc/lsc_client.c' and blob(data)=='3c87aa36c22130f7e83040bd24f961c679e6149a':
                # Separate approved temporal transport fix; retain the exact AWB-era
                # consumer pin by inverse projection, not an arbitrary new source.
                for before,after in (
                    (b'  if(send(descriptor,request,input_bytes,MSG_NOSIGNAL)!=(ssize_t)input_bytes||\n', b'  const ssize_t sent=send(descriptor,request,input_bytes,MSG_NOSIGNAL);\n  if(sent!=(ssize_t)input_bytes||\n'),
                    (b'    * normal absent-worker backoff or a multi-second calibration gap.\n', b'    * normal absent-worker backoff or a multi-second calibration gap.\n    * Temporal history may advance before a reply is lost: retry its\n    * unqueued (negative send) request only, not ambiguous delivery.\n'),
                    (b'   if(cached&&!attempt){close(descriptor);descriptor=-1;continue;}\n', b'   if(cached&&!attempt&&(!temporal||sent<0)){close(descriptor);descriptor=-1;continue;}\n'),
                ):
                    self.assertEqual(data.count(after),1,path)
                    data=data.replace(after,before,1)
            if path=='windows_lsc/lsc_isp_bridge.c':
                data=prior_front_lsc_gain(prior_lsc_awb_register(data.decode())).encode()
            if path=='windows_lsc/lsc_isp_bridge.c' and blob(data)=='dcc30fea8f92bed9dec464c4f7167ccb76435ca7':
                # Independent live ARC gate; retain the exact AWB consumer pin.
                for before,after in (
                    (b'if(s&&s->private_state==private_state&&s->temporal_stream==snapshot.temporal_stream)', b'const int accepted=s&&s->private_state==private_state&&s->temporal_stream==snapshot.temporal_stream;\n if(accepted)'),
                    (b'if(prop(ARC_WIN1TO1_PROP))', b'if(accepted&&prop(ARC_WIN1TO1_PROP))'),
                ):
                    self.assertEqual(data.count(after),1,path)
                    data=data.replace(after,before,1)
            self.assertEqual(blob(data),pin,path)
        lsc=(FAMILY/'windows_lsc/lsc_isp_bridge.c').read_text()
        ccm=(FAMILY/'windows_color/windows_color_bridge.c').read_text()
        ordered(lsc,'talkman_awb_applied_lookup(front,0,gains,cct,&applied)',
                'talkman_awb_applied_full_lookup(front,applied.session,applied.frame,gains,cct,&full)',
                's->original_cct_valid=direct;s->original_cct=direct?cct:0;',
                'struct lsc_request request={LSC_MAGIC,0,',
                'if(snapshot.original_cct_valid){','request.magic=LSC_ORIGINAL_CCT_MAGIC;',
                'talkman_lsc_query_sensor(front,&request,&reply)')
        ordered(ccm,'const int32_t *matrix=t->runs[lo].matrix;',
                'talkman_awb_applied_lookup(sensor,session,gains,native_cct,&applied)',
                'talkman_original_color_query(sensor,&original_request,&dynamic)',
                'if(!original_gain&&!talkman_color_query(sensor,&q,&dynamic))')
    def test_actual_v1_selection_on_neutral_records(self):
        loop=V1.split('pthread_mutex_lock(&guard);\n',1)[1].split(' pthread_mutex_unlock(&guard);',1)[0]
        word='static uint32_t word('+SOURCE.split('static uint32_t word(',1)[1].split('\n',1)[0]
        modes='static int windows_mode('+SOURCE.split('static int windows_mode(',1)[1].split('/* The pinned native port',1)[0]
        with tempfile.TemporaryDirectory(prefix='talkman-awb-gen-') as d:
            src=Path(d)/'generation.c';exe=Path(d)/'generation'
            src.write_text(HARNESS.replace('WORD_READ',word).replace('MODE_HELPERS',modes).replace('ACTUAL_LOOP',loop))
            subprocess.run(['cc','-D_GNU_SOURCE','-std=c11','-O1','-g','-Wall','-Wextra','-Werror',
                            '-fsanitize=address,undefined','-fno-pie','-no-pie',
                            '-I',str(AWB),str(src),'-o',str(exe)],check=True)
            # LeakSanitizer cannot attach to this host's already traced test
            # process. ASan/UBSan remain active; this scalar test has no
            # application-owned dynamic allocation.
            env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0:halt_on_error=1',
                     UBSAN_OPTIONS='halt_on_error=1')
            cp=subprocess.run([str(exe)],capture_output=True,text=True,env=env)
            self.assertEqual(cp.returncode,0,cp.stdout+cp.stderr)
            self.assertIn('Actual C AWB v1 selection checks PASS:',cp.stdout)
            print(cp.stdout.strip())

if __name__=='__main__': unittest.main()
