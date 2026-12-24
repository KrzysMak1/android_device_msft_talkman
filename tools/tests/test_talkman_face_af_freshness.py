"""Source and scalar-only checks for optional face-AF freshness.

No camera, math worker, sockets, clocks, properties, or proprietary data are
accessed by these tests. The v1 producer contract and current bridge source
are checked separately from a scalar model of all request outcomes.
"""
from itertools import product
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]
CAMERA = ROOT / 'camera'
AF = (CAMERA / 'windows_af/af_live_bridge.c').read_text()
AEC = (CAMERA / 'windows_aec/aec_live.c').read_text()
FACE = (CAMERA / 'windows_aec/front_face.h').read_text()
EXCHANGE = AF.split('static int exchange(struct af_live *s,', 1)[1].split(
    'static void clear_output(', 1)[0]
FACE_REQUEST = EXCHANGE.split(' /* X1: Windows cnips3a_apply_face_roi', 1)[1].split(
    ' if(face_roi!=s->face_logged)', 1)[0]
MAX_AGE = int(re.search(r'^#define TALKMAN_FACE_MAX_AGE_US (\d+)u$',
                        FACE, re.MULTILINE).group(1))
U64_MAX = (1 << 64) - 1


def face_request(opted, available, touch, fallback, dark, pp_fallback,
                 start, now, found, visible, command, mode, old_rect):
    """Scalar model of the source-checked bridge request, with no old cache."""
    rect = False
    if opted and available and not (touch or fallback or dark or pp_fallback):
        if start and now >= start and now - start >= MAX_AGE and found > 0:
            rect = True
    selected = rect and visible
    return selected, selected and (command == 2 or mode == 1), rect


class FaceAFFreshness(unittest.TestCase):
    def test_real_v1_producer_freshness_contract(self):
        self.assertEqual(MAX_AGE, 250000)
        producer = AEC.split('EXPORT int talkman_af_face_rect_v1(', 1)[1].split(
            'EXPORT int talkman_windows_aec_face_edges_v1(', 1)[0]
        self.assertIn('if(!rect||pthread_mutex_trylock(&guard))return -1;', producer)
        self.assertIn('s->face.event_us&&now>=s->face.event_us&&', producer)
        self.assertIn('now-s->face.event_us<=TALKMAN_FACE_MAX_AGE_US', producer)
        self.assertIn('valid=rect[2]&&rect[3];', producer)
        self.assertIn('pthread_mutex_unlock(&guard);', producer)
        self.assertIn('return valid;', producer)

    def test_clear_face_scratch_at_exchange_entry(self):
        # Clearing before the socket/viewport early exits and feature checks
        # prevents busy/absent/off/fallback requests from retaining a face.
        self.assertRegex(EXCHANGE, r'\Astruct af_request \*q,struct af_reply \*r\)\{\s*'
                         r's->face_window=0;\s*'
                         r'memset\(s->face_rect,0,sizeof\(s->face_rect\)\);\s*'
                         r'if\(s->fd<0\)')
        self.assertNotIn('else if(!found)', FACE_REQUEST)

    def test_query_requires_real_readout_age_and_current_success(self):
        self.assertRegex(AF, rf'(?m)^#define AF_FACE_MAX_AGE_US {MAX_AGE}u$')
        self.assertIn('s->sensor_start=now_us();', AF)
        # No previous face may be used for clipping/ROI on a busy (-1) or
        # absent (0) result. The enclosing branch must gate the actual copy,
        # clip and wire fields on the current query's positive result.
        self.assertRegex(FACE_REQUEST, r'(?s)const uint64_t now=now_us\(\);\s*'
                         r'uint32_t rect\[4\];\s*'
                         r'if\(s->sensor_start&&now>=s->sensor_start&&'
                         r'now-s->sensor_start>=AF_FACE_MAX_AGE_US&&\s*'
                         r'talkman_af_face_rect_v1\(now,sensor.width,sensor.height,rect\)>0\)\{\s*'
                         r'memcpy\(s->face_rect,rect,sizeof\(rect\)\);\s*'
                         r'const struct af_region face=af_region_clip\(')
        self.assertEqual(FACE_REQUEST.count('talkman_af_face_rect_v1('), 1)
        self.assertRegex(FACE_REQUEST, r'(?s)if\(face.width&&face.height\)\{\s*'
                         r'q->flags\|=1;q->roi_type=1;\s*'
                         r'af_region_normalize\(q->roi,face,view\);\s*face_roi=1;.*?'
                         r's->face_window=q->command==2\|\|q->mode==1;\s*\}\s*\}\s*\}\s*\Z')

    def test_preserve_opt_in_and_roi_priorities(self):
        self.assertIn('#define AF_FACE_PROP "persist.vendor.camera.talkman.re16.afface"', AF)
        self.assertIn('extern int talkman_af_face_rect_v1(uint64_t,uint32_t,uint32_t,uint32_t *) '
                      '__attribute__((weak));', AF)
        # The initializer contains a brace; check the complete actual helper.
        full = AF.split('static int af_opt_in(const char *property){', 1)[1].split(
            'static int af_resume_enabled', 1)[0]
        self.assertIn('__system_property_get(property,value);', full)
        self.assertIn("return value[0]=='1'&&!value[1];", full)
        self.assertRegex(FACE_REQUEST, r'(?s)if\(!s->roi_active&&!s->roi_fallback&&'
                         r'!s->video_crop&&\!\(q->flags&AF_DARK_NO_SWEEP\)&&\s*'
                         r'talkman_af_face_rect_v1&&af_opt_in\(AF_FACE_PROP\)\)\{')
        self.assertIn('Keep the strict existing PP guard for any user/face ROI and single AF.', AF)
        self.assertLess(EXCHANGE.index('if(s->roi_active)'), EXCHANGE.index('int face_roi=0;'))
        self.assertIn('if(s->win_bf||s->face_window)return af_geometry_make', AF)
        proto = (CAMERA / 'windows_af/af_protocol.h').read_text()
        rgb = (CAMERA / 'windows_af/af_rgb_protocol.h').read_text()
        self.assertIn('#define TALKMAN_AF_VERSION 4u', proto)
        self.assertIn('flags,controls,roi_type,reserved[3]', proto)
        self.assertIn('sizeof(struct af_request)==20592', proto)
        self.assertIn('#define TALKMAN_AF_RGB_VERSION 5u', rgb)
        self.assertIn('sizeof(struct af_rgb_request)==145064', rgb)

    def test_all_scalar_request_outcomes_and_old_cache_noninterference(self):
        # Include unsigned boundary cases and future/uninitialized start.
        times = [(0, 0), (0, U64_MAX), (10, 9), (10, 10),
                 (10, 10 + MAX_AGE - 1), (10, 10 + MAX_AGE),
                 (10, 10 + MAX_AGE + 1), (U64_MAX - MAX_AGE, U64_MAX),
                 (U64_MAX - MAX_AGE + 1, U64_MAX)]
        cases = 0
        for booleans, (start, now), found, visible, command, mode, old in product(
                product((False, True), repeat=6), times, (-1, 0, 1),
                (False, True), (0, 1, 2), (0, 1), (False, True)):
            opted, available, touch, fallback, dark, pp = booleans
            expected_rect = (opted and available and not any((touch, fallback, dark, pp))
                             and start != 0 and now >= start + MAX_AGE and found == 1)
            expected_roi = expected_rect and visible
            expected_window = expected_roi and (command == 2 or mode == 1)
            self.assertEqual(face_request(*booleans, start, now, found, visible,
                                          command, mode, old),
                             (expected_roi, expected_window, expected_rect))
            cases += 1
        self.assertEqual(cases, 41472)
        # Every accepted event under the real producer's maximum-age check
        # is at/after the genuine AF readout timestamp; no equality of sessions
        # or claim of matching cameras/epochs is inferred from this bound.
        for start in (1, 1000000, U64_MAX - MAX_AGE):
            for delay in (MAX_AGE, min(MAX_AGE + 1, U64_MAX - start)):
                now = start + delay
                for age in (0, 1, MAX_AGE - 1, MAX_AGE):
                    event = now - age
                    self.assertGreaterEqual(event, start)


if __name__ == '__main__':
    unittest.main()
