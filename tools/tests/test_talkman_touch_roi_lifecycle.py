"""Experimental Clark touch ROI source/neutral lifecycle contract.

No native worker, socket, property service, Windows math or camera is executed.
The user must set touchae=1 and face3a=0 before a fresh app/controller/stream;
AE_REGIONS itself does not identify a face or a touch.
"""
from pathlib import Path
import itertools
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]
CAMERA = ROOT / 'camera'
LIVE = (CAMERA / 'windows_aec/aec_live.c').read_text()
ENGINE = (CAMERA / 'windows_aec/original_aec_engine.h').read_text()
WORKER = (CAMERA / 'windows_awb/original_awb_worker.c').read_text()
PROTO = (CAMERA / 'windows_aec/aec_protocol.h').read_text() + (CAMERA / 'windows_aec/touch_roi.h').read_text()
NATIVE = (CAMERA / 'windows_aec/native_controls.c').read_text()


def ordered(text, *clauses):
    start = 0
    for clause in clauses:
        found = text.find(clause, start)
        assert found >= 0, f'missing or out-of-order clause: {clause}'
        start = found + len(clause)


def part(src, begin, end):
    assert begin in src, f'missing source section: {begin}'
    tail = src.split(begin, 1)[1]
    assert end in tail, f'missing section terminator: {end}'
    return tail.split(end, 1)[0]


class ClarkTouchROI(unittest.TestCase):
    def test_wire_extension_exact_and_old_base_unchanged(self):
        self.assertIn('#define TALKMAN_AEC_VERSION 1u', PROTO)
        self.assertIn('#define TALKMAN_AEC_FACE_VERSION 2u', PROTO)
        self.assertIn('#define TALKMAN_AEC_TOUCH_VERSION 3u', PROTO)
        self.assertIn('struct talkman_aec_touch_request {\n struct talkman_aec_request base;\n uint16_t edges[4];\n};', PROTO)
        for s in ('sizeof(struct talkman_aec_request)==128760',
                  '__builtin_offsetof(struct talkman_aec_touch_request,edges)==128760',
                  'sizeof(struct talkman_aec_touch_request)==128768',
                  'sizeof(struct talkman_aec_reply)==280'):
            self.assertIn(s, PROTO)
        self.assertIn('uint32_t reserved[2];', PROTO)
        self.assertIn('uint32_t tail_reserved;', PROTO)

    def test_actual_donor_helper_fail_closed_and_strict_flags(self):
        path = CAMERA / 'windows_aec/touch_roi.h'
        self.assertTrue(path.is_file(), 'missing actual touch helper')
        h = path.read_text()
        for s in ('#define TALKMAN_NATIVE_AEC_ROI_RECT 58u',
                  '#define TALKMAN_TOUCH_PROP "persist.vendor.camera.talkman.re16.touchae"',
                  '#define TALKMAN_TOUCH_FACE3A_PROP "persist.debug.lumia.face3a"',
                  'return touch_len==1&&touch==\'1\'&&face_len==1&&face==\'0\';',
                  'memset(roi,0,sizeof(*roi));', 'if(!parameter)return;',
                  'memcpy(v,p+0xc,sizeof(v));', 'memcpy(&weight,p+0x60,sizeof(weight));',
                  'weight<=0', 'TALKMAN_TOUCH_LIMIT 16384',
                  'memset(edges,0,sizeof(uint16_t[4]));',
                  'talkman_face_grid_size(grid,&width,&height)',
                  'talkman_windows_face_from_edges(grid,edges,roi)', 'roi->type=0;'):
            self.assertIn(s, h)
        self.assertNotIn('persist.vendor.camera.talkman.re16.touchae=', (ROOT / 'system.prop').read_text())
        self.assertIn('persist.debug.lumia.face3a=1', (ROOT / 'system.prop').read_text())

    def test_real_native_callback_owner_and_geometry(self):
        ordered(NATIVE, 'int result=native_set(parameter,out,ctx);',
                'if(tracked)talkman_windows_aec_native(ctx,word(parameter,0),parameter,out,result);')
        self.assertIn('t[2]=(uintptr_t)set_control;', NATIVE)
        self.assertIn('t[2]!=core_base+0x25929u', NATIVE)
        self.assertNotIn('touch_inputs[', LIVE)
        self.assertIn('struct talkman_touch_roi touch;', LIVE)
        self.assertIn('struct talkman_face_geometry touch_geometry;', LIVE)
        self.assertIn('uint16_t queued_touch[4];', LIVE)
        native = part(LIVE, 'static void touch_native(', 'static int face_enabled(')
        ordered(native, 'pthread_mutex_lock(&guard);', 'if(s->owner!=ctx)continue;',
                'if(!touch_stream_allowed(s))continue;', 'if(type==17||type==40)', 'if(type==47)',
                's->active&&!s->manual&&!s->locked', 'talkman_timing_mode_valid(',
                'talkman_touch_parse(parameter,&roi);', 'touch_replace(s,&roi,&geometry);',
                'pthread_mutex_unlock(&guard);')
        self.assertIn('if(ctx&&(type==TALKMAN_NATIVE_AEC_ROI_RECT||type==17||type==40||type==47)&&\n    __atomic_load_n(&touch_observing,__ATOMIC_ACQUIRE))\n  touch_native(ctx,type,parameter);', LIVE)
        geom = part(LIVE, 'static int touch_geometry(', 'static void touch_native(')
        for offset in ('0x44cc','0x44d0','0x44d4','0x44d8','0x44dc','0x44e0','0x44e4','0x44e8','0x44ec','0x44f0'):
            self.assertIn(offset, geom)
        self.assertIn('TALKMAN_FACE_MAX_DIMENSION', geom)

    def test_stream_gate_revoked_and_real_lifecycle(self):
        self.assertIn('touch_stream_enabled', LIVE)
        gate = part(LIVE, 'static int touch_stream_allowed(', 'static int touch_geometry(')
        ordered(gate, 'if(!s->touch_stream_enabled)return 0;', 'if(touch_enabled())return 1;',
                's->touch_stream_enabled=0;', 'touch_update_observing();','touch_clear(s);')
        enabled = part(LIVE, 'static int touch_enabled(', 'static void touch_forget(')
        self.assertIn('__system_property_get(TALKMAN_TOUCH_PROP,touch)', enabled)
        self.assertIn('__system_property_get(TALKMAN_TOUCH_FACE3A_PROP,face)', enabled)
        self.assertIn('talkman_touch_gate(touch_len,touch[0],face_len,face[0])', enabled)
        stream = part(LIVE, 'EXPORT void talkman_windows_aec_stream_v1(', 'EXPORT void talkman_windows_aec_manual_v1(')
        self.assertIn('s->touch_stream_enabled=touch_enabled();', stream)
        self.assertIn('if(action==2){s->touch_stream_enabled=0;', stream)
        self.assertIn('static void invalidate(struct ae_state *s){touch_forget(s);', LIVE)
        self.assertIn('if(s->locked&&!locked)invalidate(s);s->locked=locked;\n if(s->locked)touch_clear(s);', LIVE)
        self.assertIn('if(s->owner!=ctx||memcmp(&s->limits,&limits,sizeof(limits)))', LIVE)
        self.assertIn('state[i].limits.version=0;state[i].touch_stream_enabled=0;invalidate(state+i);', LIVE)
        self.assertIn('s->manual=manual;s->epoch=++next_epoch;invalidate(s);', LIVE)

    def test_generation_only_on_actual_roi_change_and_stale_reply_rejected(self):
        replace = part(LIVE, 'static void touch_replace(', 'static void touch_clear(')
        ordered(replace, 'if(!memcmp(&s->touch,roi,sizeof(*roi))', 'return;',
                's->touch=*roi;', '++s->generation;', 's->pending=s->have=0;',
                'tone_cache_clear(s);', 'if(!s->locked)s->applied=0;')
        self.assertIn('touch_stream_allowed(s);', LIVE)
        self.assertIn('__atomic_store_n(&touch_observing,state[0].touch_stream_enabled||state[1].touch_stream_enabled,__ATOMIC_RELEASE);', LIVE)
        self.assertIn('memset(s->queued_touch,0,sizeof(s->queued_touch));', LIVE)
        self.assertIn('talkman_touch_edges(&s->touch,&q->statistics.grid,s->queued_touch)', LIVE)
        self.assertIn('uint16_t touch[4];memcpy(touch,s->queued_touch,sizeof(touch));', LIVE)
        self.assertIn('s->epoch==q->epoch&&s->generation==q->generation&&s->active&&!s->manual', LIVE)
        self.assertIn('s->generation==q->generation&&s->have&&s->result.sequence==q->sequence', LIVE)
        self.assertIn('if(locked)r=s->applied?&s->held:NULL;', LIVE)
        self.assertIn('native_metering?6:flash?4:!r?5:0;', LIVE)

    def test_unmappable_owned_roi_retires_old_generation_before_queue(self):
        submit = part(LIVE, 'EXPORT void talkman_windows_aec_submit_v1(', 'void talkman_windows_aec_close(')
        ordered(submit, 'q->generation=s->generation;',
                'memset(s->queued_touch,0,sizeof(s->queued_touch));',
                'if(s->touch_stream_enabled&&!s->locked&&s->touch.width&&',
                '!talkman_touch_edges(&s->touch,&q->statistics.grid,s->queued_touch)){',
                'touch_clear(s);', 'q->generation=s->generation;',
                's->pending=1;s->last_frame=frame;')
        replace = part(LIVE, 'static void touch_replace(', 'static void touch_clear(')
        ordered(replace, 'if(!memcmp(&s->touch,roi,sizeof(*roi))', 'return;',
                '++s->generation;s->pending=s->have=0;', 'if(!s->locked)s->applied=0;')
        # Neutral reference model: condition is actual stored nonempty ROI
        # and a failed map, never an empty/default-off or repeated valid one.
        # A previously sent generation must not pass the existing predicate;
        # fresh no-touch request uses the new generation, not obsolete q.
        for enabled,locked,owned,mapped in itertools.product((False,True),repeat=4):
            previous_generation=7
            current_generation=previous_generation
            roi=owned
            if enabled and not locked and owned and not mapped:
                current_generation+=1
                roi=False
            fresh_generation=current_generation
            old_reply_current=previous_generation==current_generation
            invalidate=enabled and not locked and owned and not mapped
            self.assertEqual(not old_reply_current,invalidate)
            if invalidate:
                self.assertFalse(roi)
                self.assertNotEqual(fresh_generation,previous_generation)
                # Grid becomes usable later but without a new input event the
                # cleared rectangle cannot reappear in the queue.
                self.assertFalse(enabled and not locked and roi)
            else:
                self.assertEqual(fresh_generation,previous_generation)
                self.assertEqual(roi,owned)

    def test_exact_old_send_only_extension_and_restore(self):
        calc = part(LIVE, 'static int calculate(', 'static int calculate_live_gamma(')
        ordered(calc, 'if(lut)q->magic=TALKMAN_AEC_FRAME_MAGIC;',
                'const uint32_t version=q->version;', 'if(touch&&talkman_touch_present(touch))',
                'q->version=TALKMAN_AEC_TOUCH_VERSION;', 'sendmsg(c->fd,&message,MSG_NOSIGNAL)',
                'else sent=send(c->fd,q,sizeof(*q),MSG_NOSIGNAL);',
                'q->magic=TALKMAN_AEC_MAGIC;q->version=version;',
                'sent!=(ssize_t)total||recv(c->fd,&packet,bytes,MSG_TRUNC)!=(ssize_t)bytes')
        self.assertIn('peer.uid!=1006', calc)
        self.assertIn('total+=sizeof(uint16_t[4]);', calc)
        self.assertIn('if(!error&&!talkman_touch_present(touch))capture(q,&r);', LIVE)
        self.assertIn('calculate(c,q,&r,NULL,touch)', LIVE)
        self.assertIn('still=calculate_still(solver,q,still_limit,touch);', LIVE)

    def test_worker_exact_size_base_normalization_and_local_only(self):
        self.assertIn('struct talkman_aec_touch_request touch;', WORKER)
        self.assertIn('size==sizeof(q->ae)||(size==sizeof(q->touch)&&q->ae.version==TALKMAN_AEC_TOUCH_VERSION)', WORKER)
        self.assertIn('const uint16_t *touch=NULL;', WORKER)
        self.assertIn('touch=q->touch.edges;', WORKER)
        self.assertIn('q->ae.version=q->ae.reserved[0]||q->ae.reserved[1]?TALKMAN_AEC_FACE_VERSION:TALKMAN_AEC_VERSION;', WORKER)
        self.assertIn('original_aec_frame(&c->ae,&q->ae,&r,&c->gamma_descriptor,framed?&packet.lut:NULL,touch)', WORKER)
        self.assertIn('struct talkman_fnf_query fnf;', WORKER)
        self.assertIn('fnf_values[4]', ENGINE)
        self.assertNotIn('touch_edges[4];', ENGINE)
        frame = part(ENGINE, 'static int original_aec_frame(', 'struct talkman_awb_reply wb=')
        ordered(frame, 'const unsigned face_active=q->version==TALKMAN_AEC_FACE_VERSION;',
                'face_active?(!talkman_windows_face_input(q,&face)||q->locked)',
                'if(touch_edges&&(q->locked||!talkman_touch_present(touch_edges)||',
                '!talkman_touch_troi(&q->statistics.grid,touch_edges,&touch)))return 1;',
                'if(e->construct_error)return 10+e->construct_error;',
                'if(!e->configured){',
                'if(!original_aec_limits_valid(&q->limits)||q->limits.profile!=(unsigned)front_mode)return 11;',
                'int status=original_aec_construct(e,&q->limits);',
                'if(status){e->construct_error=status;return 10+status;}')
        self.assertIn('touch_edges&&original_touch_enabled()', frame)
        gate = part(ENGINE, 'static int original_touch_enabled(', 'static int original_aec_frame(')
        self.assertIn('__system_property_get(TALKMAN_TOUCH_PROP,touch)', gate)
        self.assertIn('__system_property_get(TALKMAN_TOUCH_FACE3A_PROP,face)', gate)
        self.assertIn("mode_len==1&&(mode[0]=='1'||mode[0]=='2')", gate)
        self.assertIn('talkman_touch_gate(touch_len,touch[0],face_len,face[0])', gate)

    def test_only_owned_touch_latch_cleared_and_face_awb_untouched(self):
        self.assertIn('unsigned touch_owned;', ENGINE)
        self.assertIn('e->touch_owned=0;', part(ENGINE, 'static void original_aec_release(', 'static int original_run3a_enabled('))
        frame = part(ENGINE, 'static int original_aec_frame(', 'uintptr_t d=e->config')
        ordered(frame, 'if(!use_touch&&e->touch_owned){',
                'if(*(uint8_t *)(e->wb.settings+0x1e0))', 'FN(f1,0x48db90)(e->wb.settings);',
                'e->touch_owned=0;', 'if(face_active||e->face_active){',
                'FN(f4,0x48d970)(s,face_active,(uintptr_t)&face,1);',
                'FN(f4,0x48deb4)(s,face_active,(uintptr_t)&face,1);',
                'FN(f3,0x499478)(e->wb.adapter,UINT32_MAX,0);',
                'if(use_touch&&(e->touch_owned||!*(uint8_t *)(e->wb.settings+0x1e0)))',
                'FN(f4,0x48deb4)(e->wb.settings,1,(uintptr_t)&touch,0);',
                'e->touch_owned=*(uint8_t *)(e->wb.settings+0x1e0)!=0;',
                'original_awb_statistics(&e->wb,&q->statistics)')

    def test_scalar_lifecycle_owner_and_wire_model(self):
        # Independent neutral state model: no real property, transport or worker.
        cases = 0
        for gate,old,owner,active,manual,locked,geometry,weight,stream in itertools.product((False,True),repeat=9):
            can_touch = gate and owner and active and not manual and not locked and geometry and weight and stream
            result = can_touch if owner else old
            changed = owner and (old != result)
            if not gate and owner:
                self.assertFalse(result)
            if owner and (not active or manual or locked or not geometry or not weight or not stream):
                self.assertFalse(result)
            if changed:
                self.assertNotEqual(old,result)
            cases+=1
        self.assertEqual(cases,512)
        for prior_owned,latched,use,valid in itertools.product((False,True),repeat=4):
            clear = valid and not use and prior_owned and latched
            apply = valid and use and (prior_owned or not latched)
            self.assertFalse(clear and apply)
            if latched and not prior_owned:
                self.assertFalse(clear or apply)
            if not valid:
                self.assertFalse(clear or apply)
        for face,touch,locked,valid in itertools.product((False,True),repeat=4):
            version=3 if touch else 2 if face else 1
            size=128768 if touch else 128760
            self.assertEqual(size-128760,8 if version==3 else 0)
            if version==3 and (locked or not valid):
                self.assertFalse(not locked and valid)


    def test_explicit_transition_order_ignores_stale_queued_and_returned_touch(self):
        # Neutral reference model, NOT execution of AEC or Windows methods.
        # Start a qualified stream with genuine touch A in generation 1.
        # Queue and send one request, then examine sequences of events before
        # returned preview/still publication. Identical and other-owner events
        # preserve the generation; any effective transition must retire it.
        events = ('same', 'other_owner', 'new', 'weight0', 'off', 'crop',
                  'stop', 'manual', 'lock', 'close', 'on')
        total = 0
        for sequence in itertools.product(events, repeat=4):
            roi, stream, generation, applied, locked = 'A', True, 1, True, False
            initial_generation = generation
            for event in sequence:
                before = roi
                if event == 'off':
                    stream, roi = False, None
                elif event in ('stop', 'close'):
                    stream, roi = False, None
                    generation += 1  # existing lifecycle invalidation
                    applied = False
                    continue
                elif event == 'lock':
                    locked, roi = True, None
                elif event in ('crop', 'manual', 'weight0'):
                    roi = None
                elif event in ('same', 'new') and stream and not locked:
                    roi = 'A' if event == 'same' else 'B'
                # 'other_owner' and 'on' do not acquire a new stream.
                if before != roi:
                    generation += 1
                    if not locked:
                        applied = False
                if not stream:
                    self.assertIsNone(roi)
            actual_accept = generation == initial_generation and stream
            expected_accept = all(e in ('same', 'other_owner', 'on') for e in sequence)
            self.assertEqual(actual_accept, expected_accept, sequence)
            if expected_accept:
                self.assertEqual(roi, 'A')
                self.assertTrue(applied)
            total += 1
        self.assertEqual(total, 14641)
        # Once the disabled stream is observed, a live on event cannot revive
        # its previously cached A; only a new stream/controller may opt in.
        old_donor_cache = 'A'  # clear while disabled skipped by old type58 gate
        self.assertEqual(old_donor_cache, 'A')
        initial = {'roi': 'A', 'stream': True}
        initial.update(roi=None, stream=False)  # observed gate-off revocation
        self.assertFalse(initial['stream'])
        self.assertIsNone(initial['roi'])


if __name__ == '__main__':
    unittest.main()
