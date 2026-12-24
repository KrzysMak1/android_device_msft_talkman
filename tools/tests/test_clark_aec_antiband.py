"""Source contract of the isolated PR35 anti-banding opt-in.

The companion C test exercises only the pure header on synthetic bytes.
This fixture inspects real source integration, never a camera worker,
Windows payload, property service, socket, or device.
"""
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]
CAMERA = ROOT / 'camera-clark'
AEC = (CAMERA / 'windows_aec/original_aec_engine.h').read_text()
AWB = (CAMERA / 'windows_awb/original_awb_engine.h').read_text()
WORKER = (CAMERA / 'windows_awb/original_awb_worker.c').read_text()
LIVE = (CAMERA / 'windows_aec/aec_live.c').read_text()
FRAME = AEC.split('static int original_aec_frame(', 1)[1]
RELEASE = AEC.split('static void original_aec_release(', 1)[1].split('static int original_run3a_enabled(', 1)[0]


class ClarkAECAntiband(unittest.TestCase):
    def test_exact_mode_property_off_and_field_contract(self):
        path = CAMERA / 'windows_aec/aec_antiband.h'
        self.assertTrue(path.is_file(), 'missing actual donor anti-band helper')
        h = path.read_text()
        for declaration in (
                '#define TALKMAN_ANTIBAND_PROPERTY "persist.vendor.camera.talkman.re16.antiband"',
                '#define TALKMAN_ANTIBAND_MODE_OFFSET 0x14u',
                '#define TALKMAN_ANTIBAND_INHIBIT_OFFSET 0xa8u',
                'if(!strcmp(value,"50"))return 1;', 'if(!strcmp(value,"60"))return 2;',
                'struct talkman_antiband {uint32_t saved;unsigned active;};',
                'if(!a->active){memcpy(&a->saved,settings+TALKMAN_ANTIBAND_MODE_OFFSET,4);a->active=1;}',
                'memcpy(settings+TALKMAN_ANTIBAND_MODE_OFFSET,&mode,4);',
                'settings[TALKMAN_ANTIBAND_INHIBIT_OFFSET]=0;',
                'memcpy(settings+TALKMAN_ANTIBAND_MODE_OFFSET,&a->saved,4);a->active=0;'):
            self.assertIn(declaration, h)
        self.assertIn('if(!strcmp(value,"60"))return 2;\n return 0;', h)
        self.assertNotRegex((CAMERA / 'properties.mk').read_text(),
                            r'persist\.vendor\.camera\.talkman\.re16\.antiband\s*=')
        self.assertIn('persist.vendor.camera.talkman.re16.',
                      (CAMERA / 'sepolicy/property_contexts').read_text())

    def test_only_real_unlocked_ae_pass_applies_after_settings_rebuild(self):
        self.assertIn('#include "aec_antiband.h"', AEC[:1000])
        self.assertIn('static void original_antiband_frame(struct original_aec_engine *e){', AEC)
        helper = AEC.split('static void original_antiband_frame(', 1)[1].split('typedef uintptr_t (*micopt_f2)', 1)[0]
        self.assertIn('char value[PROP_VALUE_MAX]={0};', helper)
        self.assertIn('__system_property_get(TALKMAN_ANTIBAND_PROPERTY,value);', helper)
        self.assertIn('const uint32_t mode=talkman_antiband_mode(value);', helper)
        self.assertIn('talkman_antiband_apply(&e->antiband,(uint8_t *)e->wb.settings,mode);', helper)
        guard = 'if(*(uint8_t *)(d+0xa4)&&ae_u32(d,0x4c)!=5&&!q->locked){\n  FN(f3,0x48cc5c)(s,ae_u32(d,0x3c),0);\n  original_antiband_frame(e);'
        self.assertIn(guard, FRAME)
        self.assertEqual(AEC.count('original_antiband_frame(e);'), 1)
        self.assertLess(FRAME.index(guard), FRAME.index('FN(f6,0x4891b0)(e->aec,input,s+4,previous,d+8,e->commands+0xa4);'))
        self.assertIn('ae_w32(d,0x3c,5);\n  ae_w32(s,0x2b8,still_limit);', FRAME)
        self.assertIn('if(FN(f3,0x48e490)(s,(uintptr_t)bounds,0))return 8;', AEC)

    def test_per_client_state_reset_and_real_backing(self):
        self.assertIn('struct talkman_antiband antiband;uint32_t antiband_logged;', AEC[:3000])
        self.assertIn('e->antiband=(struct talkman_antiband){0};e->antiband_logged=0;', RELEASE)
        self.assertIn('if(e->configured&&e->wb.settings){FN(f3,0x48bf5c)(e->wb.settings,0,0);memset((void *)e->wb.settings,0,0x3ac);FN(f1,0x48c71c)(e->wb.settings);}', RELEASE)
        self.assertLess(RELEASE.index('e->configured=0;e->face_active=0;'),
                        RELEASE.index('e->antiband=(struct talkman_antiband){0}'))
        self.assertIn('if(e->wb.tuning){if(original_awb_reset(&e->wb))return 1;}\n else if(original_awb_construct(&e->wb))return 1;', AEC)
        self.assertIn('if(!e->tuning||!e->settings||!e->statistics)return 1;', AWB)
        self.assertIn('memset((void *)e->settings,0,0x3ac);FN(f1,0x48c71c)(e->settings);', AWB)
        self.assertIn('e->settings=(uintptr_t)calloc(1,0x3ac);', AWB)
        self.assertIn('struct original_aec_engine ae;', WORKER)
        self.assertIn('struct math_client clients[8]={0};', WORKER)
        self.assertIn('original_aec_release(&c->ae);', WORKER)

    def test_existing_worker_protocol_and_native_ownership(self):
        module = (CAMERA / 'windows_awb/Android.mk').read_text().split('LOCAL_MODULE := talkman-stock-awbd', 1)[1]
        self.assertIn('LOCAL_SRC_FILES := original_awb_worker.c', module)
        self.assertIn('LOCAL_VENDOR_MODULE := true', module)
        self.assertIn('LOCAL_MULTILIB := 32', module)
        self.assertIn('#include "../windows_aec/original_aec_engine.h"', WORKER)
        proto = (CAMERA / 'windows_aec/aec_protocol.h').read_text()
        self.assertIn('#define TALKMAN_AEC_VERSION 1u', proto)
        self.assertIn('#define TALKMAN_AEC_FACE_VERSION 2u', proto)
        self.assertIn('sizeof(struct talkman_aec_request)==128760', proto)
        self.assertIn('sizeof(struct talkman_aec_reply)==280', proto)
        self.assertIn('int error=calculate(c+chosen,q,&r,frame_lut_enabled()?&lut:NULL);', LIVE)
        self.assertIn('native_metering?6:flash?4:!r?5:0;', LIVE)
        self.assertIn('if(locked&&s->applied)r=&s->held;', LIVE)
        self.assertNotIn('TALKMAN_ANTIBAND_PROPERTY', LIVE)
        self.assertNotIn('TALKMAN_ANTIBAND_PROPERTY', WORKER)

    def test_actual_donor_c_test_present(self):
        p = CAMERA / 'windows_aec/tests/test_antiband.c'
        self.assertTrue(p.is_file())
        s = p.read_text()
        self.assertIn('talkman_antiband_apply(&a,s,0);', s)
        self.assertIn('assert(!memcmp(s,before,sizeof(s))&&!a.active);', s)
        self.assertIn('assert(word(s)==2&&a.saved==word(before));', s)
        self.assertIn('assert(word(s)==word(before)&&s[TALKMAN_ANTIBAND_INHIBIT_OFFSET]==1&&!a.active);', s)


if __name__ == '__main__':
    unittest.main()
