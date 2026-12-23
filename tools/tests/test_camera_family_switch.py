"""Evaluate both TALKMAN_CAMERA_FAMILY settings with GNU make and stubbed build functions.

This reads the real makefiles; it is not a build. Set TALKMAN_VENDOR_MK to the pinned
vendor/msft/talkman/talkman-vendor.mk to test the filter against the real file instead of the
small sample below.
"""
import collections
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
NEED_MAKE = shutil.which('make') is None

SAMPLE_VENDOR = ''.join(
    'PRODUCT_COPY_FILES += vendor/msft/talkman/proprietary/%s:%s\n' % (src, dst) for src, dst in [
        ('vendor/bin/mm-qcamera-daemon', '$(TARGET_COPY_OUT_VENDOR)/bin/mm-qcamera-daemon'),
        ('vendor/lib/liboemcamera.so', '$(TARGET_COPY_OUT_VENDOR)/lib/liboemcamera.so'),
        ('vendor/lib/libmmcamera2_sensor_modules.so', '$(TARGET_COPY_OUT_VENDOR)/lib/libmmcamera2_sensor_modules.so'),
        ('vendor/lib64/libmmcamera2_q3a_core.so', '$(TARGET_COPY_OUT_VENDOR)/lib64/libmmcamera2_q3a_core.so'),
        ('vendor/lib/libchromatix_imx377_common.so', '$(TARGET_COPY_OUT_VENDOR)/lib/libchromatix_imx377_common.so'),
        ('vendor/lib/libthermalclient.so', '$(TARGET_COPY_OUT_VENDOR)/lib/libthermalclient.so'),
        ('bin/ATFWD-daemon', '$(TARGET_COPY_OUT_VENDOR)/bin/ATFWD-daemon'),
    ]) + ('PRODUCT_COPY_FILES += $(LOCAL_PATH)/proprietary/product/lib64/libaptX_encoder.so:'
          '$(TARGET_COPY_OUT_PRODUCT)/lib64/libaptX_encoder.so\n')

CORE_BLOBS = ['VENDOR/bin/mm-qcamera-daemon', 'VENDOR/lib/libmmcamera2_sensor_modules.so',
              'VENDOR/lib/liboemcamera.so']
CORE_MODULES = ['camera.msm8992', 'libmmcamera_interface', 'libmmjpeg_interface', 'libqomx_core',
                'init.talkman.camera.rc']

COMMON = r'''
TARGET_COPY_OUT_VENDOR := VENDOR
TARGET_COPY_OUT_SYSTEM := system
TARGET_COPY_OUT_PRODUCT := product
TARGET_BOARD_PLATFORM := msm8992
TARGET_ARCH := arm64
TARGET_DEVICE := talkman
is-board-platform-in-list = true
'''

PRODUCT_MK = COMMON + r'''
inherit-product-if-exists =
include device/msft/talkman/camera-family.mk
# Only the camera-relevant part of the product: device.mk and the vendor choice.
# As in product config, LOCAL_PATH is the directory of the inherited makefile.
inherit-product = $(if $(filter %talkman-vendor.mk %clark-vendor.mk,$(1)),$(eval LOCAL_PATH := $(patsubst %/,%,$(dir $(1))))$(eval include $(1)))$(if $(filter %talkman-lumiacamera.mk,$(1)),$(eval include $(1)))
LOCAL_PATH := device/msft/talkman
include device/msft/talkman/device.mk
$(eval $(shell sed -n '/^include device\/msft\/talkman\/camera-family.mk/,/^endif/p' device/msft/talkman/lineage_talkman.mk | sed 's/$$/\n/' >vendor-choice.mk))
include vendor-choice.mk
all:
	$(foreach f,$(PRODUCT_COPY_FILES),$(info COPY $(f)))
	$(foreach p,$(PRODUCT_PACKAGES),$(info PACKAGE $(p)))
	$(foreach p,$(PRODUCT_SYSTEM_PROPERTIES),$(info SYSPROP $(p)))
	$(foreach p,$(PRODUCT_VENDOR_PROPERTIES),$(info VENPROP $(p)))
	@:
'''

BUILD_MK = COMMON + r'''
DEVICE_PATH := device/msft/talkman
my-dir = $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))
all-makefiles-under = $(wildcard $(1)/*/Android.mk)
all-subdir-makefiles = $(call all-makefiles-under,$(call my-dir))
first-makefiles-under = $(call all-makefiles-under,$(1))
symlink-file =
local-generated-sources-dir = gen
intermediates-dir-for = gen
local-intermediates-dir = gen
CLEAR_VARS := clear.mk
BUILD_SHARED_LIBRARY := module.mk
BUILD_STATIC_LIBRARY := module.mk
BUILD_HEADER_LIBRARY := module.mk
BUILD_EXECUTABLE := module.mk
BUILD_PREBUILT := module.mk
TARGET_OUT := system
TARGET_OUT_ETC := system/etc
TARGET_OUT_VENDOR := VENDOR
TARGET_OUT_VENDOR_ETC := VENDOR/etc
TARGET_OUT_SYSTEM_EXT_ETC := system_ext/etc
include device/msft/talkman/camera-family.mk
include device/msft/talkman/camera/Android.mk
include device/msft/talkman/camera-sensors/Android.mk
include device/msft/talkman/camera-clark/Android.mk
include vendor/msft/talkman-camera-clark/Android.mk
all:
	@:
'''

CLEAR_MK = ''.join('LOCAL_%s :=\n' % v for v in (
    'MODULE MODULE_STEM MODULE_CLASS MODULE_PATH MODULE_RELATIVE_PATH MODULE_SUFFIX VENDOR_MODULE '
    'UNINSTALLABLE_MODULE SYSTEM_EXT_MODULE SRC_FILES PREBUILT_MODULE_FILE MODULE_SYMLINKS').split())
MODULE_MK = ('$(info MODULE|$(LOCAL_MODULE)|$(LOCAL_MODULE_STEM)|$(LOCAL_MODULE_PATH)|'
             '$(LOCAL_MODULE_RELATIVE_PATH)|$(LOCAL_MODULE_CLASS)|$(LOCAL_UNINSTALLABLE_MODULE))\n')


@unittest.skipIf(NEED_MAKE, 'GNU make not installed')
class CameraFamilySwitch(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        top = cls.top = Path(cls.tmp.name)
        dev = top / 'device/msft/talkman'
        shutil.copytree(ROOT, dev, ignore=shutil.ignore_patterns(
            '.git', 'prebuilts', '__pycache__', 'kernel-headers', 'rom'), symlinks=True)
        pinned = top / 'vendor/msft/talkman'
        pinned.mkdir(parents=True)
        real = os.environ.get('TALKMAN_VENDOR_MK')
        (pinned / 'talkman-vendor.mk').write_text(Path(real).read_text() if real else SAMPLE_VENDOR)
        cls.clark_vendor = top / 'vendor/msft/talkman-camera-clark'
        shutil.copytree(dev / 'camera-clark/extract/vendor-tree', cls.clark_vendor)
        (top / 'clear.mk').write_text(CLEAR_MK)
        (top / 'module.mk').write_text(MODULE_MK)
        (top / 'product.mk').write_text(PRODUCT_MK)
        (top / 'build.mk').write_text(BUILD_MK)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def make(self, makefile, family):
        env = {k: v for k, v in os.environ.items()
               if k != 'TALKMAN_CAMERA_FAMILY' and not k.startswith(('CITYMAN_', 'TALKMAN_HILL', 'MAKE'))}
        if family is not None:
            env['TALKMAN_CAMERA_FAMILY'] = family
        return subprocess.run(['make', '--no-print-directory', '-f', makefile], cwd=self.top,
                              env=env, capture_output=True, text=True)

    def extracted(self):
        """Create empty stand-ins for what extract-all.sh writes."""
        text = (self.top / 'device/msft/talkman/camera-clark/clark-vendor.mk').read_text()
        block = text[text.index('talkman_clark_need := '):text.index('talkman_clark_missing')]
        block = block.replace('\\\n', ' ')
        for word in re.findall(r'\$\(TALKMAN_CLARK_VENDOR\)/([^\s)]+)', block):
            target = self.clark_vendor / word
            target.parent.mkdir(parents=True, exist_ok=True)
            target.touch()
        prefix = re.search(r'\$\(addprefix (\S+), (.*)\)', block)
        for word in prefix.group(2).split():
            target = self.top / prefix.group(1).rstrip(',') / word
            target.parent.mkdir(parents=True, exist_ok=True)
            target.touch()

    def product(self, family):
        self.extracted()
        run = self.make('product.mk', family)
        self.assertEqual(run.returncode, 0, run.stderr)
        out = collections.defaultdict(list)
        for line in run.stdout.splitlines():
            kind, _, value = line.partition(' ')
            out[kind].append(value)
        return out

    def modules(self, family):
        run = self.make('build.mk', family)
        self.assertEqual(run.returncode, 0, run.stderr)
        return [line.split('|')[1:] for line in run.stdout.splitlines() if line.startswith('MODULE|')]

    def test_each_family_has_one_core_stack(self):
        for family in (None, 'angler', 'clark'):
            with self.subTest(family=family):
                product = self.product(family)
                dests = collections.Counter(c.split(':')[1] for c in product['COPY'])
                for dest in CORE_BLOBS:
                    self.assertEqual(dests[dest], 1, dest)
                modules = self.modules(family)
                names = collections.Counter(m[0] for m in modules)
                self.assertEqual([n for n, c in names.items() if c > 1], [], 'duplicate modules')
                for name in CORE_MODULES:
                    self.assertEqual(names[name], 1, name)
                    self.assertEqual(product['PACKAGE'].count(name), 1, name)
                installed = collections.Counter(
                    (m[2], m[3], m[4], m[1] or m[0]) for m in modules if m[5] != 'true')
                self.assertEqual([k for k, c in installed.items() if c > 1], [])

    def test_vendor_copies_do_not_collide_with_each_other_or_modules(self):
        for family in ('angler', 'clark'):
            with self.subTest(family=family):
                product = self.product(family)
                camera = [c.split(':')[1] for c in product['COPY']
                          if re.search(r'camera|chromatix|actuator|oemcamera|jpeg|flash_', c.split(':')[1])
                          and not c.split(':')[1].startswith('system/etc/permissions')]
                self.assertEqual(len(camera), len(set(camera)))
                # A copy rule may not install what one of the family's modules installs.
                built = {m[1] or m[0] for m in self.modules(family) if m[0] in product['PACKAGE']}
                for dest in camera:
                    name = dest.rsplit('/', 1)[1]
                    self.assertNotIn(name, built)
                    self.assertNotIn(name[:-3] if name.endswith('.so') else name, built)

    def test_packages_exist_in_the_selected_family(self):
        other = {'angler': 'camera-clark', 'clark': 'camera'}
        platform = re.compile(r'^(android\.|camera\.device@|vendor\.qti\.|com\.google\.)')
        for family in other:
            with self.subTest(family=family):
                names = {m[0] for m in self.modules(family)}
                packages = self.product(family)['PACKAGE']
                wanted = [p for p in packages
                          if re.search(r'mmcamera|chromatix|actuator|libtalkman|talkman-(icaros|stock|hill)|qomx|mmjpeg|camera', p)
                          and not platform.match(p)
                          and p not in ('libsensor_camera_stub', 'libcamera_delayfree')]
                self.assertEqual([p for p in wanted if p not in names], [])

    def test_clark_drops_the_angler_camera_copies_only(self):
        angler = self.product('angler')['COPY']
        clark = self.product('clark')['COPY']
        kept = [c for c in angler if c.startswith('vendor/msft/talkman/') and c in clark]
        aptx = [c for c in angler if 'libaptX_encoder' in c]
        self.assertTrue(aptx)
        self.assertEqual(aptx, [c for c in clark if 'libaptX_encoder' in c])
        self.assertTrue(any(c.endswith(('/ATFWD-daemon', '/libthermalclient.so')) for c in kept))
        self.assertFalse([c for c in clark if c.startswith('vendor/msft/talkman/')
                          and re.search(r':VENDOR/(lib(64)?/(libmmcamera|libchromatix)|bin/mm-qcamera)', c)])

    def test_properties_follow_the_family(self):
        angler, clark = self.product('angler'), self.product('clark')
        self.assertIn('persist.camera.eis.enable=0', angler['SYSPROP'])
        self.assertIn('persist.camera.CDS=Off', angler['SYSPROP'])
        self.assertIn('persist.camera.eis.enable=1', clark['SYSPROP'])
        self.assertIn('persist.camera.eis.enable=1', clark['VENPROP'])
        self.assertNotIn('persist.camera.CDS=Off', clark['SYSPROP'])
        self.assertFalse([p for p in clark['SYSPROP'] + clark['VENPROP'] if 'hillflash' in p
                          or 'hillapply' in p], 'Hill flash stays opt-in')

    def test_clark_has_one_camera_app_as_on_19_1(self):
        angler, clark = self.product('angler'), self.product('clark')
        self.assertIn('Arco', angler['PACKAGE'])
        self.assertNotIn('AparatLumia', angler['PACKAGE'])
        self.assertIn('AparatLumia', clark['PACKAGE'])
        self.assertNotIn('Arco', clark['PACKAGE'])
        app = (ROOT / 'apps/lumiacamera/Android.mk').read_text()
        self.assertIn('LOCAL_OVERRIDES_PACKAGES := Snap Camera2 Aperture Arco', app)
        import hashlib
        apk = (ROOT / 'apps/lumiacamera/AparatLumia.apk').read_bytes()
        self.assertIn(hashlib.sha256(apk).hexdigest(), (ROOT / 'apps/lumiacamera/README.md').read_text())

    def test_media_files_follow_the_family(self):
        # The stubbed LOCAL_PATH expands late, so only the directory tail is checked.
        for family in ('angler', 'clark'):
            media = [c.split(':')[0] for c in self.product(family)['COPY']
                     if re.search(r'/etc/media_(codecs|profiles)(_V1_0)?\.xml$', c)]
            self.assertTrue(media, family)
            self.assertEqual({'camera-clark/configs/' in c for c in media}, {family == 'clark'}, media)
        base = (ROOT / 'configs/media_codecs.xml').read_text()
        clark = (ROOT / 'camera-clark/configs/media_codecs.xml').read_text()
        self.assertEqual(clark, base.replace('encoder-input-buffers" value="9"',
                                             'encoder-input-buffers" value="11"'))

    def test_missing_app_assets_are_skipped(self):
        assets = self.clark_vendor / 'proprietary/vendor/etc/lumiacamera'
        copies = lambda: [c for c in self.product('clark')['COPY'] if 'etc/lumiacamera/' in c]
        self.assertEqual(copies(), [])
        (assets / 'fonts').mkdir(parents=True)
        (assets / 'fonts/segoeui.ttf').touch()
        try:
            self.assertEqual([c.split(':')[1] for c in copies()], ['VENDOR/etc/lumiacamera/fonts/segoeui.ttf'])
        finally:
            shutil.rmtree(assets)

    def test_default_follows_the_extraction(self):
        default = self.product(None)
        self.assertIn('AparatLumia', default['PACKAGE'])
        explicit = self.product('angler')
        self.assertNotIn('AparatLumia', explicit['PACKAGE'])
        hidden = self.top / 'missing-vendor'
        self.clark_vendor.rename(hidden)
        try:
            run = self.make('product.mk', None)
        finally:
            hidden.rename(self.clark_vendor)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertIn('PACKAGE Arco', run.stdout)
        self.assertNotIn('PACKAGE AparatLumia', run.stdout)

    def test_the_choice_is_printed_once_by_the_board_config(self):
        board = (ROOT / 'BoardConfig.mk').read_text()
        self.assertEqual(board.count('$(info talkman camera family:'), 1)
        for family, reason in ((None, 'found, set TALKMAN_CAMERA_FAMILY=angler'),
                               ('angler', 'set by TALKMAN_CAMERA_FAMILY')):
            (self.top / 'say.mk').write_text(
                'include device/msft/talkman/camera-family.mk\n'
                'include device/msft/talkman/camera-family.mk\n'
                '$(info $(TALKMAN_CAMERA_FAMILY_REASON))\nall:\n\t@:\n')
            run = self.make('say.mk', family)
            self.assertIn(reason, run.stdout)

    def test_wrong_values_fail(self):
        for value in ('', 'Clark', 'cityman', 'angler clark', '%'):
            for makefile in ('product.mk', 'build.mk'):
                with self.subTest(value=value, makefile=makefile):
                    run = self.make(makefile, value)
                    self.assertNotEqual(run.returncode, 0)
                    self.assertIn('TALKMAN_CAMERA_FAMILY must be', run.stderr)

    def test_clark_without_extraction_fails_clearly(self):
        hidden = self.top / 'missing-vendor'
        self.clark_vendor.rename(hidden)
        try:
            run = self.make('product.mk', 'clark')
        finally:
            hidden.rename(self.clark_vendor)
        self.assertNotEqual(run.returncode, 0)
        self.assertIn('extract-all.sh', run.stderr)

    def test_clark_required_arc_prebuilts(self):
        # The GPU executable is a product package; the latter two are
        # LOCAL_REQUIRED_MODULES of talkman-icarosd. Only empty stand-ins.
        self.extracted()
        rom = self.top / 'device/msft/talkman/camera-clark/windows_arc/rom'
        required = ('talkman-icaros-gpu', 'talkman-icaros-hdr-pair',
                    'talkman-icaros-direct-analyzer')
        for name in required:
            (rom / name).touch()
        for name in ('talkman-icaros-temp-gpu', 'talkman-icaros-worker'):
            # Both optional workers remain absent throughout the test.
            (rom / name).unlink(missing_ok=True)
        for name in required:
            with self.subTest(missing=name):
                path = rom / name
                path.unlink()
                try:
                    run = self.make('product.mk', 'clark')
                    self.assertNotEqual(run.returncode, 0)
                    self.assertIn('TALKMAN_CAMERA_FAMILY=clark: missing ' +
                                  str(path.relative_to(self.top)) + ' - run', run.stderr)
                finally:
                    path.touch()
        run = self.make('product.mk', 'clark')
        self.assertEqual(run.returncode, 0, run.stderr)
        for name in required:
            (rom / name).unlink()
        try:
            run = self.make('product.mk', 'angler')
            self.assertEqual(run.returncode, 0, run.stderr)
            self.assertIn('PACKAGE Arco', run.stdout)
        finally:
            for name in required:
                (rom / name).touch()

    def test_one_camera_daemon_service_per_family(self):
        dev = ROOT
        imported = [p for p in (dev / 'rootdir/etc').glob('*.rc')
                    if re.search(r'^service qcamerasvr ', p.read_text(), re.M)]
        self.assertEqual(imported, [], 'qcamerasvr belongs to the family rc')
        for rc in ('camera/init.talkman.camera.rc', 'camera-clark/rootdir/etc/init.talkman.camera.rc'):
            self.assertEqual(len(re.findall(r'^service qcamerasvr ', (dev / rc).read_text(), re.M)), 1, rc)
        self.assertIn('import /vendor/etc/init/hw/init.talkman.camera.rc',
                      (dev / 'rootdir/etc/init.talkman.rc').read_text())

    def test_vendor_tree_hashes_match_the_manifest(self):
        import hashlib
        base = ROOT / 'camera-clark/extract'
        for line in (base / 'sha256-manifest.txt').read_text().splitlines():
            fields = line.split('\t')
            if len(fields) == 5 and fields[2] == 'vendor-tree':
                data = (base / fields[4]).read_bytes()
                self.assertEqual(hashlib.sha256(data).hexdigest(), fields[0], fields[4])


if __name__ == '__main__':
    unittest.main()
