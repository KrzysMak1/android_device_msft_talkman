"""Check the existing AWB reset's partial-construction precondition.

This is strictly a source + abstract ownership/order test. It does not
construct original Windows objects, allocate on behalf of the camera,
invoke a math worker, read calibration, or simulate a successful solver.
"""
from itertools import product
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]
CAMERA = ROOT / 'camera'
ENGINE = (CAMERA / 'windows_awb/original_awb_engine.h').read_text()
WORKER = (CAMERA / 'windows_awb/original_awb_worker.c').read_text()
AEC = (CAMERA / 'windows_aec/original_aec_engine.h').read_text()
RESET = ENGINE.split('static int original_awb_reset(struct original_awb_engine *e){',
                     1)[1].split('static int original_awb_construct(', 1)[0]
CONSTRUCT = ENGINE.split('static int original_awb_construct(', 1)[1].split(
    'static int original_awb_statistics(', 1)[0]


def symbolic_reset(tuning, statistics, settings, old_adapter, new_adapter):
    """Names represent old code edges, not calls to any original function."""
    if not tuning or not statistics or not settings:
        return 1, ()
    operations = []
    if old_adapter:
        operations += ['destroy_old_adapter', 'free_old_adapter', 'clear_old_adapter']
    operations += ['create_adapter', 'clear_standalone_face', 'zero_settings',
                   'construct_settings', 'clear_statistics_face', 'read_facemap']
    return (0 if new_adapter else 1), tuple(operations)


class AWBResetOwnership(unittest.TestCase):
    def test_require_complete_backing_before_any_reset_operation(self):
        # Checking adapter is deliberately not required: the old reset may
        # create it. The guard must come before even the old adapter cleanup.
        self.assertRegex(RESET, r'\A\s*(?:/\*[^*]*\*/\s*)?'
                         r'if\(!e->tuning\|\|!e->settings\|\|!e->statistics\)return 1;\s*'
                         r'if\(e->adapter\)')

    def test_preserve_real_complete_reset_order_and_adapter_failure(self):
        actions = ('if(e->adapter){FN(f1,0x497354)(e->adapter);'
                   'pool_free((void *)e->adapter);e->adapter=0;}',
                   'e->adapter=FN(f6,0x497048)', 'e->standalone_face=0;',
                   'memset((void *)e->settings,0,0x3ac);', 'FN(f1,0x48c71c)(e->settings);',
                   'FN(f4,0x494d84)(e->statistics,0,0,e->settings+0x334);',
                   'e->facemap=original_facemap_enabled();', 'return e->adapter?0:1;')
        positions = [RESET.index(action) for action in actions]
        self.assertEqual(positions, sorted(positions))
        self.assertEqual(RESET.count('FN('), 4)
        self.assertEqual(RESET.count('pool_free('), 1)
        self.assertEqual(RESET.count('memset('), 1)
        self.assertIn('return !(value[0]==\'0\'&&!value[1]);', ENGINE)

    def test_constructor_can_leave_tuning_after_actual_partial_failure(self):
        positions = [CONSTRUCT.index(action) for action in (
            'if(!t)return 4;', 'e->tuning=t;e->adapter=FN(f6,0x497048)',
            'e->statistics=FN(f0,0x490ab4)();', 'e->settings=(uintptr_t)calloc(1,0x3ac);',
            'if(!e->adapter||!e->statistics||!e->settings)return 5;',
            'FN(f1,0x48c71c)(e->settings);e->facemap=original_facemap_enabled();return 0;')]
        self.assertEqual(positions, sorted(positions))

    def test_actual_standalone_and_gamma_reset_callers_keep_wb_across_close(self):
        closed = WORKER.split('static void close_math_client(struct math_client *c){',
                              1)[1].split('int main(', 1)[0]
        self.assertIn('c->fd=-1;c->protocol=0;', closed)
        self.assertIn('original_aec_release(&c->ae);', closed)
        self.assertNotIn('c->wb', closed)
        self.assertIn('if(!c->protocol){int status=c->wb.tuning?original_awb_reset(&c->wb):'
                      'original_awb_construct(&c->wb);if(status){close_math_client(c);continue;}c->protocol=4;}', WORKER)
        self.assertIn('if(reset){\n     int status=c->wb.tuning?original_awb_reset(&c->wb):original_awb_construct(&c->wb);\n'
                      '     if(status){close_math_client(c);continue;}\n', WORKER)
        # Kelvin does not call this reset; this narrow guard is not a claim of
        # recovery or safety for every other partial-construction caller.
        self.assertIn('if(!c->protocol){if(!c->wb.tuning&&original_awb_construct(&c->wb))', WORKER)

    def test_actual_aec_retry_preserves_awb_backing_and_propagates_reset_error(self):
        released = AEC.split('static void original_aec_release(struct original_aec_engine *e){',
                             1)[1].split('static int original_run3a_enabled', 1)[0]
        self.assertIn('if(e->configured&&e->wb.settings)', released)
        self.assertNotIn('e->wb.tuning=', released)
        self.assertNotIn('e->wb.statistics=', released)
        self.assertNotIn('e->wb.settings=', released)
        self.assertIn('e->configured=0;e->face_active=0;', released)
        construct = AEC.split('static int original_aec_construct(', 1)[1]
        self.assertIn('if(e->wb.tuning){if(original_awb_reset(&e->wb))return 1;}\n'
                      ' else if(original_awb_construct(&e->wb))return 1;', construct)
        self.assertIn('if(e->construct_error)return 10+e->construct_error;\n'
                      ' if(!e->configured){\n'
                      '  if(!original_aec_limits_valid(&q->limits)||q->limits.profile!=(unsigned)front_mode)return 11;\n'
                      '  int status=original_aec_construct(e,&q->limits);\n'
                      '  if(status){e->construct_error=status;return 10+status;}\n'
                      ' }', AEC)

    def test_abstract_reset_all_ownership_outcomes(self):
        work = ('create_adapter', 'clear_standalone_face', 'zero_settings',
                'construct_settings', 'clear_statistics_face', 'read_facemap')
        destruction = ('destroy_old_adapter', 'free_old_adapter', 'clear_old_adapter')
        cases = 0
        for tuning, stats, settings, old, new in product((False, True), repeat=5):
            ready = all((tuning, stats, settings))
            expected = (0 if ready and new else 1,
                        ((destruction if old else ()) + work) if ready else ())
            self.assertEqual(symbolic_reset(tuning, stats, settings, old, new), expected)
            cases += 1
        self.assertEqual(cases, 32)
        # Constructor published tuning before its final pointer checks. A
        # retained slot may choose reset after close, even on failure 5.
        for adapter, stats, settings, retry_adapter in product((False, True), repeat=4):
            if adapter and stats and settings:
                continue  # initial construction completed
            status, operations = symbolic_reset(True, stats, settings, adapter, retry_adapter)
            if not stats or not settings:
                self.assertEqual((status, operations), (1, ()))
            else:
                # Only the previous adapter was missing; the old reset can
                # recreate it and uses its genuine creation result.
                self.assertFalse(adapter)
                self.assertEqual((status, operations), (0 if retry_adapter else 1, work))


if __name__ == '__main__':
    unittest.main()
