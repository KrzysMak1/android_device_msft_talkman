"""Talkman 19.1 3A construction-error containment: source + neutral ownership model.

No native Windows solver, worker, camera, socket, property service, allocation
failure or hardware is exercised. The source branch selects the abstract
control-flow variant; symbolic tokens represent owned allocations only.
The baseline AWB reset guard is separate owner review #39; close/reuse here
means only the existing client boundary, not qualified native AWB recovery.
"""
from dataclasses import dataclass
from hashlib import sha1
from itertools import product
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]
CAMERA = ROOT / 'camera'
ENGINE = (CAMERA / 'windows_aec/original_aec_engine.h').read_text()
WORKER = (CAMERA / 'windows_awb/original_awb_worker.c').read_text()
RELEASE = ENGINE.split('static void original_aec_release(', 1)[1].split('static int original_run3a_enabled(', 1)[0]
CONSTRUCT = ENGINE.split('static int original_aec_construct(', 1)[1].split('static int original_bracketing_set_mode(', 1)[0]
FRAME = ENGINE.split('static int original_aec_frame(', 1)[1]
OLD = ' if(!e->configured){int status=original_aec_construct(e,&q->limits);if(status)return 10+status;}\n'
FIELD = ' int construct_error; /* sticky raw constructor failure until client release */\n'
RESET = ' e->construct_error=0;\n'
NEW = (' /* configured marks the settings bind for release, not complete construction. */\n'
       ' if(e->construct_error)return 10+e->construct_error;\n'
       ' if(!e->configured){\n'
       '  if(!original_aec_limits_valid(&q->limits)||q->limits.profile!=(unsigned)front_mode)return 11;\n'
       '  int status=original_aec_construct(e,&q->limits);\n'
       '  if(status){e->construct_error=status;return 10+status;}\n'
       ' }\n')
PINNED = {
    'windows_awb/original_awb_worker.c': '99d52e9bd128653169afc4faf8d5200d0a286441',
    'windows_awb/Android.mk': 'd0a66310cae54961243fecc91d08428fdbda0f6e',
    'windows_aec/aec_live.c': '8f5bf750e80ebd7871da62b606229f5f6f234ee8',
    'windows_aec/aec_protocol.h': '77a3dc3145001b6ee63964a121c43a49489f8d54',
    'windows_aec/physical_timing.h': '6f2e77c4b096260fb1e69eefb0b33ab1466c26e3',
    'windows_aec/original_tone_shadow.h': '910e54de7ca37adb66f06e479ff7467a0b2595bb',
}


def blob(data):
    return sha1(f'blob {len(data)}\0'.encode() + data).hexdigest()


def ordered(text, *clauses):
    start = 0
    for clause in clauses:
        found = text.find(clause, start)
        assert found >= 0, f'missing or out-of-order clause: {clause}'
        start = found + len(clause)


# Actual constructor stages: native settings bound before these errors and
# success. The first 3/4 can already own one or more original C allocations.
BOUND = {0, 5, 6, 7, 9, 10, 8}
ALLOCATED = BOUND | {3, 4}
SOURCE_GUARD = 'if(e->construct_error)return 10+e->construct_error;' in FRAME
SOURCE_LATCH = 'if(status){e->construct_error=status;return 10+status;}' in FRAME
SOURCE_PREFLIGHT = 'if(!original_aec_limits_valid(&q->limits)||q->limits.profile!=(unsigned)front_mode)return 11;' in FRAME
SOURCE_RESET = RESET in RELEASE


@dataclass
class Slot:
    # Previous valid limits survive actual release; zero means fresh slot.
    limits: int = 0
    bound: bool = False
    sticky: int = 0
    attempts: int = 0
    native_constructs: int = 0
    owned: bool = False
    overwritten: int = 0
    frame_paths: int = 0
    releases: int = 0

    def frame(self, limits, raw=0, outer_valid=True,
              limits_valid=True, frame_status=0):
        # Branch selection corresponds to real source ordering, not native math.
        if not outer_valid:
            return 1
        if SOURCE_GUARD and self.sticky:
            return 10 + self.sticky
        if not self.bound:
            if SOURCE_PREFLIGHT and not limits_valid:
                return 11
            self.attempts += 1
            if not limits_valid:  # Existing construct's own pure guard.
                return 11
            self.native_constructs += 1
            if raw in ALLOCATED:
                self.overwritten += self.owned
                self.owned = True
            if raw in BOUND:
                self.bound = True
            if raw:
                if SOURCE_LATCH:
                    self.sticky = raw
                return 10 + raw
            self.limits = limits
        if self.limits != limits:
            return 2
        self.frame_paths += 1  # reaching frame path is not a valid native result
        return frame_status

    def release(self):
        # Existing release already owns AEC cleanup; no asserted native rollback.
        self.owned = False
        self.bound = False
        self.releases += 1
        if SOURCE_RESET:
            self.sticky = 0


class TalkmanAECConstructSticky(unittest.TestCase):
    def test_exact_three_source_changes_and_unmodified_native_paths(self):
        self.assertEqual(ENGINE.count(FIELD), 1)
        self.assertEqual(ENGINE.count(RESET), 1)
        self.assertEqual(ENGINE.count(NEW), 1)
        self.assertNotIn(OLD, ENGINE)
        old = ENGINE.replace(FIELD, '', 1).replace(RESET, '', 1).replace(NEW, OLD, 1)
        for path, digest in PINNED.items():
            self.assertEqual(blob((CAMERA / path).read_bytes()), digest, path)
        # Exact owner baseline or sole independent public #39 reset guard.
        # Do not let unrelated AWB changes pass by treating the pin as optional.
        awb = (CAMERA / 'windows_awb/original_awb_engine.h').read_bytes()
        base = 'ab23086eb27eeb2aeccc0dad9b0b254a0a5d90dc'
        guarded = '7030160e2efb2e43099a1983986644d749a65e5a'
        digest = blob(awb)
        self.assertIn(digest, (base, guarded))
        section = awb.split(b'static int original_awb_reset(', 1)[1].split(
            b'static int original_awb_construct(', 1)[0]
        guard = b'if(!e->tuning||!e->settings||!e->statistics)return 1;'
        if digest == guarded:
            self.assertEqual(section.count(guard), 1)
            self.assertLess(section.index(guard), section.index(b'if(e->adapter)'))
        else:
            self.assertNotIn(guard, section)

    def test_real_request_validation_and_construction_failure_order(self):
        ordered(FRAME, 'if(gamma_descriptor)*gamma_descriptor=0;',
                'if(q->magic!=TALKMAN_AEC_MAGIC',
                'face_active?(!talkman_windows_face_input(q,&face)||q->locked)',
                'still_limit&&(q->locked||still_limit!=q->limits.max_exposure_us',
                'q->ev_sixths< -18||q->ev_sixths>18)return 1;', NEW,
                'if(memcmp(&e->limits,&q->limits,sizeof(e->limits)))return 2;',
                'if(face_active||e->face_active){', 'original_awb_statistics(&e->wb,&q->statistics)',
                'if(ae_u32(ae_u32(e->aec,8),4))return 3;')
        ordered(CONSTRUCT, 'if(!original_aec_limits_valid(l)||l->profile!=(unsigned)front_mode)return 1;',
                'if(e->wb.tuning){if(original_awb_reset(&e->wb))return 1;}',
                'else if(original_awb_construct(&e->wb))return 1;',
                'return 2;e->factory_iso=iso;', 'return 3;', 'return 4;', 'e->configured=1;',
                'return 5;', 'return 6;', 'return 7;', 'return 9;', 'return 10;', 'return 8;',
                'e->limits=*l;', 'e->configured=1;return 0;')
        self.assertNotIn('construct_error', CONSTRUCT)
        self.assertEqual(ENGINE.count('original_aec_construct(e,&q->limits)'), 1)
        self.assertIn('if(status)return 100+status;', FRAME)

    def test_existing_cleanup_and_real_worker_caller_scope(self):
        ordered(RELEASE, 'if(e->aec)', 'if(e->results)', 'if(e->config)',
                'if(e->configured&&e->wb.settings)', 'if(e->micopt)',
                'free((void *)e->commands);free((void *)e->caps);free((void *)e->hardware);',
                'e->configured=0;e->face_active=0;', RESET)
        self.assertEqual(ENGINE.count('e->construct_error=0;'), 1)
        self.assertNotIn('e->limits=', RELEASE)
        self.assertEqual(FRAME.count('e->construct_error=status;'), 1)
        self.assertNotIn('original_aec_release(', FRAME)
        ordered(WORKER, 'struct original_aec_engine ae;',
                'static void close_math_client(', 'c->fd=-1;c->protocol=0;original_aec_release(&c->ae);',
                'struct math_client clients[8]={0};', 'if(size<=0){close_math_client(c);continue;}',
                'r.status=original_aec_frame(&c->ae,&q->ae,&r,&c->gamma_descriptor,framed?&packet.lut:NULL);',
                'c->gamma_frame=c->gamma_sequence=0;c->gamma_ready=0;', 'if(!r.status',
                'packet.ae=r;', 'if(send(c->fd,&packet,bytes,MSG_NOSIGNAL)!=(ssize_t)bytes)close_math_client(c);',
                'else{clients[slot].fd=client;clients[slot].protocol=0;}')
        tone = (CAMERA / 'windows_aec/original_tone_shadow.h').read_text()
        ordered(tone, 'reply->status ||', 'return;', 's = calloc(', 'if (!FN(tone_bg_fn')
        live = (CAMERA / 'windows_aec/aec_live.c').read_text()
        self.assertIn('||r->status||', live)
        self.assertIn('const int valid=!error&&reply_valid(q,&r);', live)

    def test_every_real_failure_repeats_same_status_without_native_reuse(self):
        count = 0
        for raw, old_limits, request, next_raw, outer in product(
                range(1,11), (0,1,2), (1,2), range(11), (False,True)):
            c = Slot(limits=old_limits)
            self.assertEqual(c.frame(request, raw), 10+raw)
            self.assertEqual(c.bound, raw in BOUND)
            calls = c.native_constructs
            self.assertEqual(c.frame(request, next_raw, outer), 10+raw if outer else 1)
            self.assertEqual(c.native_constructs, calls)
            self.assertEqual(c.frame_paths, 0)
            self.assertEqual(c.overwritten, 0)
            self.assertEqual(c.sticky, raw)
            count += 1
        self.assertEqual(count, 1320)

    def test_reused_slot_same_limits_cannot_enter_incomplete_frame_path(self):
        for raw in (5,6,7,9,10,8):
            with self.subTest(raw=raw):
                c = Slot()
                self.assertEqual(c.frame(1), 0)
                c.release()
                self.assertEqual(c.limits, 1)  # Actual old field survives close.
                self.assertEqual(c.frame(1, raw), 10+raw)
                self.assertTrue(c.bound)
                # Previously construct was skipped, stale limits matched, and
                # the incomplete engine could reach frame math (modeled only).
                self.assertEqual(c.frame(1), 10+raw)
                self.assertEqual(c.frame_paths, 1)
                self.assertEqual(c.native_constructs, 2)

    def test_prebind_failure_does_not_overwrite_old_owned_tokens(self):
        for raw in (3,4):
            with self.subTest(raw=raw):
                c = Slot()
                self.assertEqual(c.frame(1, raw), 10+raw)
                self.assertTrue(c.owned)
                self.assertFalse(c.bound)
                self.assertEqual(c.frame(1, raw), 10+raw)
                self.assertEqual(c.overwritten, 0)
                self.assertEqual(c.native_constructs, 1)

    def test_malformed_initial_limits_and_other_frame_errors_do_not_poison(self):
        count = 0
        for old_limits, request, raw, outer in product((0,1,2), (1,2), range(11), (False,True)):
            c = Slot(limits=old_limits)
            self.assertEqual(c.frame(request, raw, outer, limits_valid=False), 11 if outer else 1)
            self.assertEqual(c.attempts, 0)
            self.assertEqual(c.native_constructs, 0)
            self.assertEqual(c.sticky, 0)
            self.assertEqual(c.frame(request), 0)
            self.assertEqual(c.frame_paths, 1)
            self.assertEqual(c.frame(request+1), 2)
            for status in (0,3,*range(101,109)):
                self.assertEqual(c.frame(request, frame_status=status), status)
                self.assertEqual(c.sticky, 0)
            self.assertEqual(c.native_constructs, 1)
            count += 1
        self.assertEqual(count, 132)

    def test_real_close_boundary_and_independent_slots(self):
        count = 0
        for raw, prior, next_raw, request in product(range(1,11), (0,1,2), range(11), (1,2)):
            a = Slot(limits=prior)
            b = Slot()
            self.assertEqual(b.frame(2), 0)
            self.assertEqual(a.frame(request,raw), 10+raw)
            self.assertEqual(a.frame(request),10+raw)
            old = a.limits
            a.release()
            self.assertEqual((a.limits,a.sticky,a.bound,a.owned,a.releases), (old,0,False,False,1))
            self.assertEqual(a.frame(request,next_raw),10+next_raw if next_raw else 0)
            self.assertEqual(a.native_constructs,2)
            self.assertEqual(b.sticky,0)
            self.assertEqual(b.frame(2),0)
            self.assertEqual(b.native_constructs,1)
            count += 1
        self.assertEqual(count,660)


if __name__ == '__main__':
    unittest.main()
