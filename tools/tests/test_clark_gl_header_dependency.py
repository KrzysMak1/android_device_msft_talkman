"""Check the Clark camera module's direct Khronos header dependency.

The selected frameworks/native producer is gl_headers, declared in
opengl/Android.bp at 2366c0f273df2d37a667e96c1c267d3459bf4568 (blob
37dc9314e2f0ad6cacfd4b8eecc53572702384e4) with vendor_available and the
opengl/include export. This test evaluates the device Make declarations;
it does not emulate Soong, provide substitute GL headers, compile the HAL,
or exercise its optional preview effect.
"""
from pathlib import Path
import os
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
CLARK = ROOT / 'camera-clark/QCamera2'
ORIGINAL_HEADERS = ('display_headers', 'generated_kernel_headers',
                    'media_plugin_headers')
ORIGINAL_SHARED = ('libbinder', 'liblog', 'libhardware', 'libutils',
                   'libcutils', 'libdl', 'libsync', 'libmmcamera_interface',
                   'libmmjpeg_interface', 'libui', 'libcamera_metadata',
                   'libqdMetaData', 'libnativewindow')


def selected_camera_module(family):
    """Evaluate the real selected family and QCamera2 Makefiles.

    Capture only camera module metadata at BUILD_SHARED_LIBRARY. The neutral
    build macro stand-ins deliberately neither compile nor link anything;
    traversal is limited to the QCamera2 Makefile in the selected family.
    """
    board = (ROOT / 'BoardConfig.mk').read_text()
    only32 = re.search(r'^BOARD_QTI_CAMERA_32BIT_ONLY\s*:=\s*(\w+)$',
                       board, re.MULTILINE).group(1)
    with tempfile.TemporaryDirectory() as work:
        top = Path(work)
        fields = ('LOCAL_MODULE', 'LOCAL_VENDOR_MODULE', 'LOCAL_32_BIT_ONLY',
                  'LOCAL_HEADER_LIBRARIES', 'LOCAL_SHARED_LIBRARIES',
                  'LOCAL_SRC_FILES')
        (top / 'clear.mk').write_text(''.join(f'{name} :=\n' for name in fields))
        (top / 'prebuilt.mk').write_text('# no build actions\n')
        (top / 'shared.mk').write_text(
            '$(info HAL|' + '|'.join(f'$(strip $({name}))' for name in fields) + ')\n')
        (top / 'Makefile').write_text(
            'TARGET_ARCH := arm64\nTARGET_BOARD_PLATFORM := msm8992\n'
            f'BOARD_QTI_CAMERA_32BIT_ONLY := {only32}\n'
            'my-dir = $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))\n'
            'all-makefiles-under = $(1)/QCamera2/Android.mk\n'
            'first-makefiles-under =\n'
            'is-board-platform-in-list = $(if $(filter $(TARGET_BOARD_PLATFORM),$(1)),true)\n'
            f'CLEAR_VARS := {top}/clear.mk\nBUILD_PREBUILT := {top}/prebuilt.mk\n'
            f'BUILD_SHARED_LIBRARY := {top}/shared.mk\n'
            f'include {ROOT}/camera-family.mk\n'
            f'include {ROOT}/camera-clark/Android.mk\n'
            f'include {ROOT}/camera/Android.mk\n'
            'all:\n\t@:\n')
        env = {k: v for k, v in os.environ.items()
               if not k.startswith(('TALKMAN_', 'MAKE'))}
        run = subprocess.run(['make', '--no-print-directory',
                              f'TALKMAN_CAMERA_FAMILY={family}'],
                             cwd=top, env=env, capture_output=True, text=True,
                             check=True)
        rows = [line.split('|')[1:] for line in run.stdout.splitlines()
                if line.startswith('HAL|')]
        if len(rows) != 1 or len(rows[0]) != len(fields):
            raise AssertionError(f'Expected exactly one camera module: {run.stdout}')
        return dict(zip(fields, rows[0]))


class ClarkGLHeaderDependency(unittest.TestCase):
    def test_clark_declares_direct_gl_header_library(self):
        module = selected_camera_module('clark')
        self.assertEqual(module['LOCAL_HEADER_LIBRARIES'].split(),
                         [*ORIGINAL_HEADERS, 'gl_headers'])

    def test_selected_channel_requires_khronos_declarations(self):
        module = selected_camera_module('clark')
        self.assertIn('HAL3/QCamera3Channel.cpp', module['LOCAL_SRC_FILES'].split())
        channel = (CLARK / 'HAL3/QCamera3Channel.cpp').read_text()
        clarity = (CLARK / 'HAL3/talkman_clarity.h').read_text()
        # The Channel include precedes any conditional compilation. The Clarity
        # includes immediately follow its header guard, not the runtime switch.
        prefix = channel.split('#include "talkman_clarity.h"', 1)
        self.assertEqual(len(prefix), 2)
        self.assertNotRegex(prefix[0], r'(?m)^\s*#\s*if(?:def|ndef)?\b')
        self.assertRegex(clarity, r'\A#ifndef TALKMAN_CLARITY_H[ \t]*\n'
                         r'#define TALKMAN_CLARITY_H[ \t]*\n(?:[ \t]*\n)*'
                         r'#include <EGL/egl\.h>\n#include <GLES3/gl3\.h>\n')
        self.assertIn('decltype(&::fn)', clarity)
        self.assertIn('CLARITY_EGL(DECL)', clarity)
        self.assertIn('CLARITY_GL(DECL)', clarity)

    def test_clark_retains_dynamic_dispatch_and_vendor_arm32_metadata(self):
        module = selected_camera_module('clark')
        self.assertEqual(module['LOCAL_MODULE'], 'camera.msm8992')
        self.assertEqual(module['LOCAL_VENDOR_MODULE'], 'true')
        self.assertEqual(module['LOCAL_32_BIT_ONLY'], 'true')
        self.assertEqual(module['LOCAL_SHARED_LIBRARIES'].split(), list(ORIGINAL_SHARED))
        clarity = (CLARK / 'HAL3/talkman_clarity.h').read_text()
        channel = (CLARK / 'HAL3/QCamera3Channel.cpp').read_text()
        self.assertIn('dlopen("libEGL.so", RTLD_NOW | RTLD_LOCAL)', clarity)
        self.assertIn('dlopen("libGLESv3.so", RTLD_NOW | RTLD_LOCAL)', clarity)
        self.assertIn('dlsym(lib,#fn)', clarity)
        self.assertIn('property_get("persist.vendor.camera.talkman.re16.clarity", prop, "0")',
                      channel)

    def test_angler_keeps_independent_header_and_shared_dependencies(self):
        module = selected_camera_module('angler')
        self.assertEqual(module['LOCAL_MODULE'], 'camera.msm8992')
        self.assertEqual(module['LOCAL_HEADER_LIBRARIES'].split(), list(ORIGINAL_HEADERS))
        self.assertEqual(module['LOCAL_SHARED_LIBRARIES'].split(), list(ORIGINAL_SHARED))
        self.assertIn('util/QCameraFlash.cpp', module['LOCAL_SRC_FILES'].split())
        self.assertNotIn('HAL3/talkman_arc_hal.cpp', module['LOCAL_SRC_FILES'].split())


if __name__ == '__main__':
    unittest.main()
