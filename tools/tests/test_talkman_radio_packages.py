"""Source-level CLI contract, with a Make-selected product and synthetic kernel tree."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
LIBS = ('libcityman_ds_target', 'libcityman_ril_init')
UIM = 'talkman-uim-activate'
OLD = ('cityman-ims-profile', 'cityman-uim-bootstrap')


class RadioPackages(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.top = Path(temp.name)
        self.device = self.top / 'device'
        self.kernel = self.top / 'kernel'
        self.kernel.mkdir()
        (self.kernel / 'Makefile').touch()
        # Copy reviewed declarations and shim only; never read the UIM source.
        for path in ('libshims/Android.mk', 'libshims/cityman_ril_stub.c', 'telephony/Android.bp'):
            dst = self.device / path
            dst.parent.mkdir(exist_ok=True, parents=True)
            shutil.copyfile(ROOT / path, dst)
        (self.device / 'telephony/talkman_uim_activate.c').touch()
        self.packages = self.top / 'product-packages.txt'
        self.packages.write_text(' '.join((*LIBS, UIM)))

    def cli(self):
        return subprocess.run([sys.executable, str(ROOT / 'tools/check-talkman-radio-packages.py'),
                               '--packages', str(self.packages), '--device', str(self.device),
                               '--kernel', str(self.kernel)], capture_output=True, text=True, timeout=5)

    def test_exact_device_make_selects_only_current_helpers(self):
        makefile = ('LOCAL_PATH := ' + str(ROOT) + '\nTARGET_DEVICE := talkman\n'
                    'include $(LOCAL_PATH)/device.mk\n$(info PACKAGES $(PRODUCT_PACKAGES))\nall:;@:\n')
        p = subprocess.run(['make', '-rR', '-s', '-f', '-'], cwd=self.top, input=makefile,
                           text=True, capture_output=True, check=True, timeout=10)
        rows = [line.removeprefix('PACKAGES ') for line in p.stdout.splitlines() if line.startswith('PACKAGES ')]
        self.assertEqual(len(rows), 1)
        self.packages.write_text(rows[0])
        res = self.cli()
        self.assertEqual(res.returncode, 0, res.stderr)
        for lib in LIBS:
            self.assertIn(lib + ': EMPTY_DECLARATION', res.stdout)
        self.assertIn(UIM + ': SOURCE_DECLARATION', res.stdout)
        for name in OLD:
            self.assertIn(name + ': NOT_SELECTED', res.stdout)
        self.assertIn('runtime: NOT_VERIFIED', res.stdout)

    def test_missing_source(self):
        (self.device / 'telephony/talkman_uim_activate.c').unlink()
        res = self.cli()
        self.assertEqual(res.returncode, 1, res.stderr)
        self.assertIn(UIM + ': MISSING_INPUT', res.stdout)

    def test_donor_recipe_is_not_assumed_functional(self):
        p = self.kernel / 'tools/cityman-ril/Android.mk'
        p.parent.mkdir(parents=True)
        p.write_text('not a known declaration\n')
        res = self.cli()
        self.assertEqual(res.returncode, 1)
        self.assertIn(LIBS[0] + ': UNKNOWN', res.stdout)
        self.assertNotIn('EMPTY_DECLARATION', res.stdout)

    def test_modified_stub_never_claimed_empty(self):
        (self.device / 'libshims/cityman_ril_stub.c').write_text('/* changed */\n')
        res = self.cli()
        self.assertEqual(res.returncode, 1)
        self.assertIn(LIBS[1] + ': UNKNOWN', res.stdout)

    def test_unavailable_kernel_not_treated_as_fallback(self):
        (self.kernel / 'Makefile').unlink()
        res = self.cli()
        self.assertEqual(res.returncode, 1)
        self.assertIn(LIBS[1] + ': UNKNOWN', res.stdout)

    def test_unselected_names_do_not_fail_current_graph(self):
        self.packages.write_text('some-other-package ' + UIM)
        res = self.cli()
        self.assertEqual(res.returncode, 0, res.stderr)
        self.assertIn(LIBS[1] + ': NOT_SELECTED', res.stdout)

    def test_historical_package_selected_needs_review(self):
        self.packages.write_text(OLD[0])
        res = self.cli()
        self.assertEqual(res.returncode, 1)
        self.assertIn(OLD[0] + ': UNKNOWN', res.stdout)

    def test_no_tracked_packages_is_inconclusive(self):
        self.packages.write_text('only-some-other-package')
        self.assertEqual(self.cli().returncode, 2)

    def test_changes_to_build_rule_are_not_assumed_equivalent(self):
        (self.device / 'telephony/Android.bp').write_text('cc_binary { enabled: false }')
        res = self.cli()
        self.assertEqual(res.returncode, 1)
        self.assertIn(UIM + ': UNKNOWN', res.stdout)

    def test_raw_make_input_is_rejected(self):
        self.packages.write_text('PRODUCT_PACKAGES += ' + UIM)
        res = self.cli()
        self.assertEqual(res.returncode, 2)
        self.assertIn('evaluated', res.stderr)

    def test_arch_qualified_names(self):
        self.packages.write_text(UIM + ':64 ' + LIBS[0] + ':32')
        res = self.cli()
        self.assertEqual(res.returncode, 0, res.stderr)
        self.assertIn(UIM + ': SOURCE_DECLARATION', res.stdout)
        self.assertIn(LIBS[0] + ': EMPTY_DECLARATION', res.stdout)

    def test_actual_make_recipe_stubs_only_without_donor(self):
        (self.top / 'clear.mk').write_text('LOCAL_MODULE :=\nLOCAL_SRC_FILES :=\n')
        (self.top / 'module.mk').write_text('$(info MODULE $(LOCAL_MODULE) $(LOCAL_SRC_FILES))\n')
        mk = ('CLEAR_VARS := clear.mk\nBUILD_SHARED_LIBRARY := module.mk\n'
              'include ' + str(ROOT / 'libshims/Android.mk') + '\nall:;@:\n')
        def stubs():
            res = subprocess.run(['make', '-rR', '-s', '-f', '-'], cwd=self.top, input=mk,
                                 check=True, text=True, capture_output=True, timeout=5)
            return [l for l in res.stdout.splitlines() if l.startswith('MODULE libcityman_')]
        self.assertEqual(stubs(), ['MODULE ' + lib + ' cityman_ril_stub.c' for lib in LIBS])
        donor = self.top / 'kernel/mmo/msm8994/tools/cityman-ril/Android.mk'
        donor.parent.mkdir(parents=True)
        donor.touch()
        self.assertEqual(stubs(), [])
