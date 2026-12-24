"""19.1 face-map integration into Clark 24, source and abstract order only.

These tests inspect the existing original-function call sites, producer and
worker declarations. They never load calibration, run a Windows solver,
open sockets, set properties, or exercise camera hardware.
"""
from itertools import product
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]
CAMERA = ROOT / 'camera-clark'
AWB = (CAMERA / 'windows_awb/original_awb_engine.h').read_text()
AEC = (CAMERA / 'windows_aec/original_aec_engine.h').read_text()
WORKER = (CAMERA / 'windows_awb/original_awb_worker.c').read_text()
RESET = AWB.split('static int original_awb_reset(struct original_awb_engine *e){',
                  1)[1].split('static int original_awb_construct(', 1)[0]
CONSTRUCT = AWB.split('static int original_awb_construct(', 1)[1].split(
    'static int original_awb_statistics(', 1)[0]
SOLVE = AWB.split('static int original_awb_solve(', 1)[1].split('static int original_awb_frame(', 1)[0]
FRAME = AEC.split('static int original_aec_frame(', 1)[1]
AEC_FACE = FRAME.split(' if(face_active||e->face_active){', 1)[1].split(
    ' struct talkman_awb_reply wb=', 1)[0]


def symbolic_reset(tuning, statistics, settings, old_adapter, new_adapter):
    if not tuning or not statistics or not settings:
        return 1, ()
    operations = []
    if old_adapter:
        operations += ['destroy_old_adapter', 'free_old_adapter', 'clear_old_adapter']
    operations += ['create_adapter', 'clear_standalone_face', 'zero_settings',
                   'construct_settings', 'clear_statistics_face', 'read_facemap']
    return (0 if new_adapter else 1), tuple(operations)


def symbolic_face_lists(profile, facemap, current, previous):
    """Existing list selectors and clear path, not their original math."""
    calls = []
    if current or previous:
        awb_face = profile == 1 or facemap
        if awb_face:
            calls.append(('awb', current, 1))
        calls.append(('aec', current, 1))
        if awb_face and not current:
            calls.append(('awb_clear_negative',))
    return tuple(calls)


class ClarkAWBFacemap(unittest.TestCase):
    def assert_order(self, source, *actions):
        for action in actions:
            self.assertIn(action, source)
        indexes = [source.index(action) for action in actions]
        self.assertEqual(indexes, sorted(indexes))

    def test_exact_donor_property_default_and_existing_module(self):
        self.assertIn('standalone_face, facemap;', AWB[:2500])
        self.assertIn('static int original_facemap_enabled(void){', AWB[:2500])
        enabled = AWB.split('static int original_facemap_enabled(void){', 1)[1].split(
            'static int original_awb_reset', 1)[0]
        self.assertIn('char value[PROP_VALUE_MAX]={0};', enabled)
        self.assertIn('__system_property_get("persist.vendor.camera.talkman.re16.facemap",value);', enabled)
        self.assertIn("return !(value[0]=='0'&&!value[1]);", enabled)
        # Default on is the donor's actual parser, not a new product override.
        self.assertNotRegex((CAMERA / 'properties.mk').read_text(),
                            r'persist\.vendor\.camera\.talkman\.re16\.facemap\s*=')
        self.assertIn('persist.vendor.camera.talkman.re16.',
                      (CAMERA / 'sepolicy/property_contexts').read_text())
        module = (CAMERA / 'windows_awb/Android.mk').read_text().split('LOCAL_MODULE := talkman-stock-awbd', 1)[1]
        self.assertIn('LOCAL_SRC_FILES := original_awb_worker.c', module)
        self.assertIn('LOCAL_VENDOR_MODULE := true', module)
        self.assertIn('LOCAL_MULTILIB := 32', module)
        for value in ('', '0', '1', '00', '10', 'off', 'true'):
            donor = not (value[:1] == '0' and not value[1:])
            self.assertEqual(donor, value != '0')

    def test_real_face_list_selection_and_explicit_clear(self):
        self.assertIn('const unsigned face_active=q->version==TALKMAN_AEC_FACE_VERSION;', FRAME)
        self.assertIn('face_active?(!talkman_windows_face_input(q,&face)||q->locked)', FRAME)
        self.assert_order(AEC_FACE,
                          'const int awb_face=q->profile==1||e->wb.facemap;',
                          'if(awb_face)\n   FN(f4,0x48d970)(s,face_active,(uintptr_t)&face,1);',
                          'FN(f4,0x48deb4)(s,face_active,(uintptr_t)&face,1);',
                          'if(awb_face&&!face_active)\n   FN(f3,0x499478)(e->wb.adapter,UINT32_MAX,0);',
                          'e->face_active=face_active;')
        # The selector flag remains 1 (the donor's touch-over-face choice),
        # not a new permission, hand-crafted ROI, or fabricated face event.
        self.assertIn('The face selector flag (r3=1) yields to the original touch-ROI lock.', AEC_FACE)
        for profile, facemap, current, previous in product((0, 1), (False, True),
                                                           (False, True), (False, True)):
            if not (current or previous):
                expected = ()
            elif profile == 0 and not facemap:
                expected = (('aec', current, 1),)
            elif current:
                expected = (('awb', True, 1), ('aec', True, 1))
            else:
                expected = (('awb', False, 1), ('aec', False, 1), ('awb_clear_negative',))
            self.assertEqual(symbolic_face_lists(profile, facemap, current, previous), expected)

    def test_actual_weight_map_precedes_awb_and_later_aec_input_builders(self):
        self.assert_order(SOLVE,
                          'const int face_active=talkman_awb_face_input(q,&face);',
                          'if(face_active||e->standalone_face){',
                          '*(uintptr_t *)(e->settings+0xb4)=face_active?(uintptr_t)&face:0;',
                          '*(uint32_t *)(e->settings+0xb8)=face_active;',
                          'if(!face_active)FN(f3,0x499478)(e->adapter,UINT32_MAX,0);',
                          'if(e->facemap)FN(f4,0x494d84)(s,*(uint32_t *)(e->settings+0xb4),*(uint32_t *)(e->settings+0xb8),e->settings+0x334);',
                          'uintptr_t input=FN(f1,0x4942ac)(s);',
                          '*(uint32_t *)(e->settings+0xac)=q->windows_mode;',
                          'if(e->flash){', 'FN(awb_f8,0x4977b8)(e->adapter,input',
                          'if(face_active){', '*(uintptr_t *)(e->settings+0xb4)=0;',
                          '*(uint32_t *)(e->settings+0xb8)=0;', 'e->standalone_face=face_active;')
        self.assertEqual(SOLVE.count('FN(f4,0x494d84)'), 1)
        # Actual success/normalization path remains in charge of stats input.
        self.assertIn('return status?status:original_awb_solve(e,q,r,0);', AWB)
        self.assert_order(FRAME, 'if(face_active||e->face_active){',
                          'int status=original_awb_statistics(&e->wb,&q->statistics);if(status)return 100+status;',
                          'original_awb_solve(&e->wb,&q->statistics,&wb,',
                          'uintptr_t input=FN(f1,0x494104)(st)')

    def test_reset_requires_backing_and_keeps_real_reset_sequence(self):
        self.assertRegex(RESET, r'\A\s*(?:/\*[^*]*\*/\s*)?'
                         r'if\(!e->tuning\|\|!e->settings\|\|!e->statistics\)return 1;\s*'
                         r'if\(e->adapter\)')
        self.assert_order(RESET,
                          'if(e->adapter){FN(f1,0x497354)(e->adapter);pool_free((void *)e->adapter);e->adapter=0;}',
                          'e->adapter=FN(f6,0x497048)', 'e->standalone_face=0;',
                          'memset((void *)e->settings,0,0x3ac);', 'FN(f1,0x48c71c)(e->settings);',
                          'FN(f4,0x494d84)(e->statistics,0,0,e->settings+0x334);',
                          'e->facemap=original_facemap_enabled();', 'return e->adapter?0:1;')
        self.assertEqual(RESET.count('FN('), 4)
        self.assertEqual(RESET.count('pool_free('), 1)
        self.assertEqual(RESET.count('memset('), 1)
        self.assert_order(CONSTRUCT, 'if(!t)return 4;', 'e->tuning=t;e->adapter=FN(f6,0x497048)',
                          'e->statistics=FN(f0,0x490ab4)();', 'e->settings=(uintptr_t)calloc(1,0x3ac);',
                          'if(!e->adapter||!e->statistics||!e->settings)return 5;',
                          'FN(f1,0x48c71c)(e->settings);e->facemap=original_facemap_enabled();return 0;')

    def test_real_reset_callers_propagate_error_instead_of_fake_recovery(self):
        closed = WORKER.split('static void close_math_client(struct math_client *c){',
                              1)[1].split('int main(', 1)[0]
        self.assertIn('c->fd=-1;c->protocol=0;', closed)
        self.assertIn('original_aec_release(&c->ae);', closed)
        self.assertNotIn('c->wb', closed)
        self.assertIn('if(!c->protocol){int status=c->wb.tuning?original_awb_reset(&c->wb):'
                      'original_awb_construct(&c->wb);if(status){close_math_client(c);continue;}c->protocol=4;}', WORKER)
        self.assertIn('if(reset){\n     int status=c->wb.tuning?original_awb_reset(&c->wb):original_awb_construct(&c->wb);\n'
                      '     if(status){close_math_client(c);continue;}\n', WORKER)
        release = AEC.split('static void original_aec_release(struct original_aec_engine *e){', 1)[1].split(
            'static int original_run3a_enabled', 1)[0]
        self.assertIn('if(e->configured&&e->wb.settings)', release)
        self.assertNotIn('e->wb.tuning=', release)
        self.assertNotIn('e->wb.statistics=', release)
        self.assertNotIn('e->wb.settings=', release)
        self.assertIn('e->configured=0;e->face_active=0;', release)
        self.assertIn('if(e->wb.tuning){if(original_awb_reset(&e->wb))return 1;}\n'
                      ' else if(original_awb_construct(&e->wb))return 1;', AEC)
        self.assertIn('if(!e->configured){int status=original_aec_construct(e,&q->limits);if(status)return 10+status;}', FRAME)
        # Kelvin does not take this reset path: no claim of general recovery.
        self.assertIn('if(!c->protocol){if(!c->wb.tuning&&original_awb_construct(&c->wb))', WORKER)

    def test_abstract_reset_ownership_outcomes(self):
        work = ('create_adapter', 'clear_standalone_face', 'zero_settings',
                'construct_settings', 'clear_statistics_face', 'read_facemap')
        destruction = ('destroy_old_adapter', 'free_old_adapter', 'clear_old_adapter')
        for tuning, stats, settings, old, new in product((False, True), repeat=5):
            ready = all((tuning, stats, settings))
            expected = (0 if ready and new else 1,
                        ((destruction if old else ()) + work) if ready else ())
            self.assertEqual(symbolic_reset(tuning, stats, settings, old, new), expected)
        for adapter, stats, settings, retry in product((False, True), repeat=4):
            if adapter and stats and settings:
                continue
            status, operations = symbolic_reset(True, stats, settings, adapter, retry)
            if not stats or not settings:
                self.assertEqual((status, operations), (1, ()))
            else:
                self.assertFalse(adapter)
                self.assertEqual((status, operations), (0 if retry else 1, work))


if __name__ == '__main__':
    unittest.main()
