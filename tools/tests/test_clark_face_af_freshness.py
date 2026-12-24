"""Clark 24 face AF donor contract and fail-closed freshness (source/scalar only).

No camera, math worker, sockets, clocks, properties, or proprietary data are
accessed or emulated. The existing protocol, actual producer/bridge/worker
source and build declarations are checked separately from scalar models.
"""
from itertools import product
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]
CAMERA = ROOT / 'camera-clark'
AF = (CAMERA / 'windows_af/af_live_bridge.c').read_text()
AEC = (CAMERA / 'windows_aec/aec_live.c').read_text()
WORKER = (CAMERA / 'windows_af/original_af_worker.c').read_text()
FACE = (CAMERA / 'windows_aec/front_face.h').read_text()
EXCHANGE = AF.split('static int exchange(struct af_live *s,', 1)[1].split(
    'static void clear_output(', 1)[0]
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


def roi_type_valid(kind, flags):
    """Model only the existing worker's ROI-kind/ROI-present acceptance."""
    return not (kind > 1 or (kind and not (flags & 1)))


class ClarkFaceAF(unittest.TestCase):
    def face_request_source(self):
        self.assertIn(' /* X1: Windows cnips3a_apply_face_roi', EXCHANGE)
        return EXCHANGE.split(' /* X1: Windows cnips3a_apply_face_roi', 1)[1].split(
            ' if(face_roi!=s->face_logged)', 1)[0]

    def test_real_v1_producer_freshness_and_geometry(self):
        self.assertEqual(MAX_AGE, 250000)
        self.assertIn('EXPORT int talkman_af_face_rect_v1(', AEC)
        producer = AEC.split('EXPORT int talkman_af_face_rect_v1(', 1)[1].split(
            'EXPORT int talkman_windows_aec_face_edges_v1(', 1)[0]
        self.assertIn('if(!rect||pthread_mutex_trylock(&guard))return -1;', producer)
        self.assertIn('const struct ae_state *s=state;', producer)
        self.assertIn('s->owner&&s->active&&!s->manual&&s->face.event_us&&now>=s->face.event_us&&', producer)
        self.assertIn('now-s->face.event_us<=TALKMAN_FACE_MAX_AGE_US&&width&&height&&vfe->w&&vfe->h', producer)
        self.assertIn('vfe->x<=sensor_w&&vfe->w<=sensor_w-vfe->x&&vfe->y<=sensor_h&&vfe->h<=sensor_h-vfe->y', producer)
        self.assertIn('rect[0]=vfe->x+box->x*vfe->w/width;rect[1]=vfe->y+box->y*vfe->h/height;', producer)
        self.assertIn('rect[2]=vfe->x+(box->x+box->w)*vfe->w/width-rect[0];', producer)
        self.assertIn('rect[3]=vfe->y+(box->y+box->h)*vfe->h/height-rect[1];', producer)
        self.assertIn('valid=rect[2]&&rect[3];', producer)
        self.assertIn('pthread_mutex_unlock(&guard);', producer)
        self.assertIn('return valid;', producer)

    def test_existing_face_owner_and_af_only_preservation(self):
        self.assertIn('static int af_face_enabled(unsigned profile){', AEC)
        self.assertIn('return !profile&&__system_property_get("persist.vendor.camera.talkman.re16.afface",value)==1&&value[0]==\'1\';', AEC)
        self.assertIn('if(profile==2||(!face_enabled(profile)&&!awb_face_enabled()&&!af_face_enabled(profile)))return;', AEC)
        self.assertIn('if(s->owner!=ctx||!s->active)', AEC)
        self.assertIn('if(!use_face&&!awb_face_enabled()&&!af_face_enabled(profile))s->face=(struct talkman_front_face){0};', AEC)
        self.assertIn('if(type==21&&!pp_crop){', AEC)
        self.assertIn('talkman_front_face_select(&s->face,boxes,count,&g,now_us());', AEC)
        # Do not silently begin collection with the entire AEC/AWB outer gate
        # disabled, or change the current legacy stream/manual input policy.
        self.assertIn('(talkman_windows_aec_mode_v1()||awb_face_enabled()))\n  face_update(ctx,type,parameter);', AEC)
        self.assertIn('if(action==0||(action==2&&s->start==start)){s->face=(struct talkman_front_face){0};', AEC)
        self.assertIn('if(s->start==start&&s->manual!=manual){s->face=(struct talkman_front_face){0};', AEC)

    def test_clear_face_scratch_at_exchange_entry(self):
        self.assertRegex(EXCHANGE[:220], r'\Astruct af_request \*q,struct af_reply \*r\)\{\s*'
                         r's->face_window=0;\s*'
                         r'memset\(s->face_rect,0,sizeof\(s->face_rect\)\);\s*'
                         r'if\(s->fd<0\)')
        self.assertNotIn('else if(!found)', self.face_request_source())

    def test_query_requires_real_readout_age_and_current_success(self):
        self.assertIn(f'#define AF_FACE_MAX_AGE_US {MAX_AGE}u\n', AF[:5000])
        self.assertIn('s->sensor_start=now_us();', AF)
        block = self.face_request_source()
        self.assertRegex(block, r'(?s)const uint64_t now=now_us\(\);\s*'
                         r'uint32_t rect\[4\];\s*'
                         r'if\(s->sensor_start&&now>=s->sensor_start&&'
                         r'now-s->sensor_start>=AF_FACE_MAX_AGE_US&&\s*'
                         r'talkman_af_face_rect_v1\(now,sensor.width,sensor.height,rect\)>0\)\{\s*'
                         r'memcpy\(s->face_rect,rect,sizeof\(rect\)\);\s*'
                         r'const struct af_region face=af_region_clip\(')
        self.assertEqual(block.count('talkman_af_face_rect_v1('), 1)
        self.assertRegex(block, r'(?s)if\(face.width&&face.height\)\{\s*'
                         r'q->flags\|=1;q->roi_type=1;\s*'
                         r'af_region_normalize\(q->roi,face,view\);\s*face_roi=1;.*?'
                         r's->face_window=q->command==2\|\|q->mode==1;\s*\}\s*\}\s*\}\s*\Z')

    def test_preserve_opt_in_module_and_roi_priorities(self):
        self.assertIn('#define AF_FACE_PROP "persist.vendor.camera.talkman.re16.afface"', AF[:5000])
        self.assertIn('extern int talkman_af_face_rect_v1(uint64_t,uint32_t,uint32_t,uint32_t *) '
                      '__attribute__((weak));', AF[:5000])
        full = AF.split('static int af_opt_in(const char *property){', 1)[1].split(
            'static int af_resume_enabled', 1)[0]
        self.assertIn('__system_property_get(property,value);', full)
        self.assertIn("return value[0]=='1'&&!value[1];", full)
        self.assertRegex(self.face_request_source(), r'(?s)if\(!s->roi_active&&!s->roi_fallback&&'
                         r'!s->video_crop&&\!\(q->flags&AF_DARK_NO_SWEEP\)&&\s*'
                         r'talkman_af_face_rect_v1&&af_opt_in\(AF_FACE_PROP\)\)\{')
        self.assertIn('Keep the strict existing PP guard for any user/face ROI and single AF.', AF)
        self.assertLess(EXCHANGE.index('if(s->roi_active)'), EXCHANGE.index('int face_roi=0;'))
        self.assertIn('if(s->win_bf||s->face_window)return af_geometry_make', AF)
        props = (CAMERA / 'properties.mk').read_text()
        self.assertNotRegex(props, r'persist\.vendor\.camera\.talkman\.re16\.afface\s*=')
        make = (CAMERA / 'windows_af/Android.mk').read_text()
        live, worker = make.split('LOCAL_MODULE := talkman-stock-afd', 1)
        self.assertIn('LOCAL_MODULE := libtalkman_windows_af', live)
        self.assertIn('af_live_bridge.c', live)
        self.assertIn('../windows_aec/aec_live.c', live)
        for declaration in (live, worker):
            self.assertIn('LOCAL_VENDOR_MODULE := true', declaration)
            self.assertIn('LOCAL_MULTILIB := 32', declaration)
        self.assertIn('original_af_worker.c', worker)

    def test_worker_accepts_only_existing_roi_kind_and_wire_layout(self):
        validator = WORKER.split('static int process_af_inner(', 1)[1].split('if(rgb){', 1)[0]
        self.assertIn('q->roi_type>1||(q->roi_type&&!(q->flags&1u))', validator)
        self.assertIn('((q->flags&1)&&!rectangle(q->roi))', validator)
        self.assertIn('(q->flags&AF_DARK_NO_SWEEP)', validator)
        setting = WORKER.split('static void af_set_view(', 1)[1].split('static int process_af_inner(', 1)[0]
        self.assertIn('if(q->flags&1)memcpy((void *)(settings+0x18),q->roi,16);', setting)
        self.assertIn('*(uint32_t *)(settings+0x28)=q->roi_type;', setting)
        proto = (CAMERA / 'windows_af/af_protocol.h').read_text()
        rgb = (CAMERA / 'windows_af/af_rgb_protocol.h').read_text()
        self.assertIn('#define TALKMAN_AF_VERSION 4u', proto)
        self.assertIn('flags,controls,roi_type,reserved[3]', proto)
        for declaration in ('offsetof(struct af_request,bf)==344',
                            'sizeof(struct af_request)==20592', 'sizeof(struct af_reply)==112'):
            self.assertIn(declaration, proto)
        self.assertIn('#define TALKMAN_AF_RGB_VERSION 5u', rgb)
        self.assertIn('struct af_rgb_request {struct af_request base;', rgb)
        for declaration in ('sizeof(struct af_rgb_payload)==124472',
                            'sizeof(struct af_rgb_request)==145064', 'sizeof(struct af_rgb_reply)==136'):
            self.assertIn(declaration, rgb)
        for kind, flags in product((0, 1, 2, 0xffffffff), range(512)):
            expected = kind == 0 or (kind == 1 and flags % 2 == 1)
            self.assertEqual(roi_type_valid(kind, flags), expected)

    def test_all_scalar_request_outcomes_and_old_cache_noninterference(self):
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
        # Every accepted event under the producer's maximum-age check is
        # at/after the AF readout timestamp; this is NOT a shared epoch proof.
        for start in (1, 1000000, U64_MAX - MAX_AGE):
            for delay in (MAX_AGE, min(MAX_AGE + 1, U64_MAX - start)):
                now = start + delay
                for age in (0, 1, MAX_AGE - 1, MAX_AGE):
                    self.assertGreaterEqual(now - age, start)


if __name__ == '__main__':
    unittest.main()
