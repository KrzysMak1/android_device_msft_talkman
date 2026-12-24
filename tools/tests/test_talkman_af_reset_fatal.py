"""Original AF fatal-reset containment, source and abstract ordering only.

No original worker, native constructor/destructor, socket, process exit,
sensor, lens, or Windows payload is invoked. Source clauses select the
symbolic loop/cleanup behavior; events are only strings.
"""
from hashlib import sha1
from itertools import product
from pathlib import Path
import unittest
from test_talkman_af_restore_sof import inverse_bridge

ROOT = Path(__file__).resolve().parents[2]
CAMERA = ROOT / 'camera'
WORKER = (CAMERA / 'windows_af/original_af_worker.c').read_text()
MAIN = WORKER.split('int main(int argc,char **argv)', 1)[1]
CONSTANT = 'enum { AF_RESET_FAILURE_STATUS = 4 };\n'
BEGIN_OLD = ' if(q->command==1&&reset_af(e))return 4;'
BEGIN_NEW = ' if(q->command==1&&reset_af(e))return AF_RESET_FAILURE_STATUS;'
SWEEP_OLD = '   return 4;\n  }\n  if((act&AFG_RESET_ENGINE)'
SWEEP_NEW = '   return AF_RESET_FAILURE_STATUS;\n  }\n  if((act&AFG_RESET_ENGINE)'
DECL = '  int retire_engine=0;\n'
LATCH = '   if(r.base.status==AF_RESET_FAILURE_STATUS)retire_engine=1;\n'
SEND_OLD = '   if(send(client,&r,bytes,MSG_NOSIGNAL)!=(ssize_t)bytes)break;'
SEND_NEW = '   if(send(client,&r,bytes,MSG_NOSIGNAL)!=(ssize_t)bytes||retire_engine)break;'
EXIT = '  if(retire_engine)_exit(66);\n'
PINNED = {
    'windows_af/original_af_engine.h': 'a721c6ca43d317b4666028f0181fe07b63979329',
    'windows_af/original_af_rgb.h': 'cdee6f5390c490d0865b9adef41d509614febbf6',
    'windows_af/af_posture_sensor.cpp': '33bf24fe18d8cc8eb71bddb098cb4f752f8ceadc',
    'windows_af/af_posture.h': 'e75e8b7d4e907dc2b93751e171ad8fee5d55f964',
    'windows_af/Android.mk': '1cb1ebe93f780c8162cb3ef99a3673f7e22df67a',
    'windows_af/talkman-stock-af.rc': 'ef29f583793817b6a828271035c32aacb2a3a3c7',
    'windows_af/af_protocol.h': 'ef7102d2ec60bf4ffbf9f6ddd2abc95ef1ee2625',
    'windows_af/af_rgb_protocol.h': 'a16cc643753dbfc6cfe22b1ac0f5b028b5d85845',
    'windows_lsc/native_lsc_worker.c': '6c2bba5ff8ea7bca6b7ed450b1738c3a665e7852',
}
# Exact 19.1 base or sole independent public face-AF #37.
BRIDGE_PINS = ('5c44ee8c5dc639c9dd4d87de2ab305360e8d283d', 'aed6a98bb38928758ab417cb28b4082356c6ee4b')


def blob(data):
    return sha1(f'blob {len(data)}\0'.encode() + data).hexdigest()


def ordered(text, *clauses):
    start = 0
    for clause in clauses:
        found = text.find(clause, start)
        assert found >= 0, f'missing or out-of-order clause: {clause}'
        start = found + len(clause)


def source_events(status, send_ok, posture, phase, rgb, next_message, valid=True):
    # Model actual main-loop control flow, never a worker or native result.
    # Fatality is selected by *actual* source latch and retirement branches.
    retired = False
    events = []
    if valid:
        events.append('process')
        retired = status == 4 and DECL in MAIN and LATCH in MAIN
        if status == 0 and phase:
            events.append('inspect')
        events.append('capture')
        events.append(('send', 'rgb' if rgb else 'base', status))
        if send_ok and not (retired and SEND_NEW in MAIN):
            events.append('receive')
            if next_message == 'packet':
                events.append('next_process')
                return tuple(events)
    if posture:
        events.append('posture_stop')
    events.append('close')
    if retired and EXIT in MAIN:
        events.append('exit66')
    else:
        events.append('accept')
    return tuple(events)


def old_nonfatal(status, send_ok, posture, phase, rgb, next_message, valid=True):
    # Independent reference for old nonfatal responses/invalid packet, not a
    # simulated camera. Normal send always precedes normal close/receive.
    prefix = ()
    if valid:
        prefix = ('process',) + (('inspect',) if status == 0 and phase else ())
        prefix += ('capture', ('send', 'rgb' if rgb else 'base', status))
        if send_ok and next_message == 'packet':
            return prefix + ('receive', 'next_process')
        if send_ok:
            prefix += ('receive',)
    return prefix + (('posture_stop',) if posture else ()) + ('close', 'accept')


class TalkmanAFResetFatal(unittest.TestCase):
    def test_exact_common_worker_source_delta_only(self):
        for addition in (CONSTANT, DECL, LATCH, EXIT, BEGIN_NEW, SWEEP_NEW, SEND_NEW):
            self.assertEqual(WORKER.count(addition), 1, addition)
        old = WORKER.replace(CONSTANT, '', 1).replace(DECL, '', 1).replace(LATCH, '', 1).replace(EXIT, '', 1)
        old = old.replace(BEGIN_NEW, BEGIN_OLD, 1).replace(SWEEP_NEW, SWEEP_OLD, 1).replace(SEND_NEW, SEND_OLD, 1)
        self.assertEqual(blob(old.encode()), '5d90bb14d609a42e3e60e8705ff55e5ddb3ad45c')
        for path, digest in PINNED.items():
            self.assertEqual(blob((CAMERA / path).read_bytes()), digest, path)
        self.assertIn(blob(inverse_bridge((CAMERA / 'windows_af/af_live_bridge.c').read_bytes())), BRIDGE_PINS)

    def test_only_two_genuine_reset_failure_paths_are_fatal(self):
        reset = WORKER.split('static int reset_af(', 1)[1].split('static int rectangle(', 1)[0]
        ordered(reset, 'if(e->adapter)FN(f1,0x48b41c)(e->adapter);',
                'memset((void *)e->adapter,0,0xdc);',
                'if(FN(f3,0x48b200)', '||FN(f1,0x48b310)(e->adapter))return 1;',
                'FN(f1,0x48c71c)(e->settings);', 'return 0;')
        inner = WORKER.split('static int process_af_inner(', 1)[1].split('static int process_af(', 1)[0]
        ordered(inner, 'q->command>2', 'return 1;', 'return 2;', 'return 3;', BEGIN_NEW,
                'if(q->command==1&&guard)guard_configure(', 'if(posture_status)return (int)posture_status;',
                'if((act&AFG_RESET_ENGINE)&&reset_af(e)){',
                'guard->cfg.enabled=0;', 'return AF_RESET_FAILURE_STATUS;',
                'if((act&AFG_RESET_ENGINE)&&q->zoom>1.f', 'return 0;')
        self.assertEqual(inner.count('return AF_RESET_FAILURE_STATUS;'), 2)
        self.assertNotIn('return 4;', inner)
        self.assertEqual(WORKER.count('reset_af(e)'), 2)
        self.assertIn('return af_posture_lost(mode,session->last_applied_us,now)?TALKMAN_AF_POSTURE_LOST:0;', WORKER)
        self.assertIn('#define TALKMAN_AF_POSTURE_LOST 15u', (CAMERA / 'windows_af/af_protocol.h').read_text())
        self.assertIn('int status=process_af_inner(e,hist,q,r,rgb,full,phase,posture_session,guard);e->statistics=legacy;return status;', WORKER)

    def test_real_reply_and_existing_cleanup_precede_retirement(self):
        ordered(MAIN, 'struct original_af_engine e={0};if(original_af_construct(&e))return 66;',
                'for(;;){', 'int client=accept4(', 'const int live=', DECL,
                'while((n=recv(client,&packet,sizeof(packet),MSG_TRUNC))>0){',
                'if(base_bytes!=sizeof(q->base)&&base_bytes!=sizeof(*q))break;',
                'struct af_rgb_reply r={.base={.magic=TALKMAN_AF_MAGIC',
                'r.base.status=(uint32_t)process_af(', LATCH,
                'if(!r.base.status&&phase&&!talkman_preview_quiet())',
                'size_t bytes=rgb?sizeof(r):sizeof(r.base);', 'capture_af_rgb(&e,q,base_bytes,&r,bytes);',
                SEND_NEW, 'if(posture.requested_sensor)af_posture_stop();', 'close(client);', EXIT)
        self.assertEqual(MAIN.count('_exit(66)'), 1)
        self.assertEqual(MAIN.count('retire_engine=1;'), 1)
        self.assertEqual(MAIN.count('process_af(&e,&hist'), 1)
        capture = WORKER.split('static void capture_af_rgb(', 1)[1].split('static void capture_pdaf(', 1)[0]
        ordered(capture, 'unsigned planes=request_bytes==sizeof(*q)&&!r->base.status&&r->version==5?9216:0;',
                'const uintptr_t rgb=original_af_rgb_planes(', 'if(ok&&planes)for(')
        self.assertIn('return statistics+(caf_rgb?0x110:0x12c);', (CAMERA / 'windows_af/original_af_rgb.h').read_text())
        self.assertIn('#include <unistd.h>', (CAMERA / 'windows_lsc/native_lsc_worker.c').read_text())
        rc = (CAMERA / 'windows_af/talkman-stock-af.rc').read_text()
        self.assertIn('service talkman-stock-af /vendor/bin/talkman-stock-afd /data/vendor/camera/windows-af.sock', rc)
        self.assertIn('restart_period 5', rc)
        self.assertNotIn('oneshot', rc)
        self.assertIn('on property:persist.camera.talkman.windowsaf=1\n    start talkman-stock-af', rc)
        self.assertIn('on property:persist.camera.talkman.windowsaf=0\n    stop talkman-stock-af', rc)
        # Stop remains the existing lease invalidation, not a fabricated join.
        stop = (CAMERA / 'windows_af/af_posture_sensor.cpp').read_text().split('extern "C" void af_posture_stop()', 1)[1]
        ordered(stop, 'std::lock_guard<std::mutex> guard(lock);', 'lastRequest = 0;', '++generation;', 'latest = {};')
        self.assertNotIn('pthread_join', stop)
        bridge = (CAMERA / 'windows_af/af_live_bridge.c').read_text()
        self.assertIn('if(r->status){disconnect_worker(s);return r->status==TALKMAN_AF_POSTURE_LOST?-7:-3;}', bridge)
        self.assertIn('if(rc){char why[28];snprintf(why,sizeof(why),"worker-exchange-%d",rc);begin_refused(s,caf,why);return 0;}', bridge)
        self.assertIn('if(exchanged||!r.input_accepted){', bridge)
        self.assertIn('restore(s,out,exchanged==-7?"posture-source-lost":"original-worker-input",frame);', bridge)

    def test_both_real_reset_failures_retire_even_if_reply_send_fails(self):
        count=0
        for origin,send_ok,posture,phase,rgb,next_message in product(
                ('BEGIN','CAF sweep'), (False,True), (False,True), (False,True), (False,True), ('packet','eof')):
            with self.subTest(origin=origin,send_ok=send_ok,posture=posture,rgb=rgb):
                events = source_events(4,send_ok,posture,phase,rgb,next_message)
                expected = ('process','capture',('send','rgb' if rgb else 'base',4))
                expected += (('posture_stop',) if posture else ()) + ('close','exit66')
                self.assertEqual(events, expected)
            count += 1
        self.assertEqual(count,64)

    def test_every_other_status_and_invalid_length_retains_old_loop(self):
        count=0
        for status,send_ok,posture,phase,rgb,next_message in product(
                tuple(i for i in range(16) if i!=4), (False,True), (False,True), (False,True), (False,True), ('packet','eof')):
            self.assertEqual(source_events(status,send_ok,posture,phase,rgb,next_message),
                             old_nonfatal(status,send_ok,posture,phase,rgb,next_message))
            count += 1
        self.assertEqual(count,480)
        # Bad packet length breaks before any process or response, as before.
        for posture,phase,rgb,next_message in product((False,True),(False,True),(False,True),('packet','eof')):
            self.assertEqual(source_events(4,True,posture,phase,rgb,next_message,False),
                             old_nonfatal(4,True,posture,phase,rgb,next_message,False))


if __name__ == '__main__':
    unittest.main()
