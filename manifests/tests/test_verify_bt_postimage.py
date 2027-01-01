"""Offline exact public Bluetooth postimage verification; no Bluetooth or network."""
from pathlib import Path
import runpy
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from test_setup_patch_status import SETUP, fixture_env

GUARD = runpy.run_path(str(SETUP.with_name("verify-patch-sources.py")))
# Exact public libbt-vendor/Android.bp from 2141b004; the existing
# talkman-manifests patch makes this mechanical replacement.
PRE = "//\n// SPDX-FileCopyrightText: 2012 The Android Open Source Project\n// SPDX-License-Identifier: Apache-2.0\n//\n\nsoong_namespace {\n}\n\ncc_library_shared {\n    name: \"libbt-vendor\",\n    owner: \"qcom\",\n    vendor: true,\n\n    cflags: [\n        \"-DBT_NV_SUPPORT\",\n        \"-DBT_NV_SUPPORT_DL\",\n        \"-Wno-enum-conversion\",\n        \"-Wno-incompatible-pointer-types-discards-qualifiers\",\n        \"-Wno-unused-function\",\n        \"-Wno-unused-label\",\n        \"-Wno-unused-parameter\",\n        \"-Wno-unused-variable\",\n        \"-Wno-user-defined-warnings\",\n    ],\n\n    srcs: [\n        \"src/bt_vendor_qcom.c\",\n        \"src/hardware.c\",\n        \"src/hci_uart.c\",\n        \"src/hci_smd.c\",\n        \"src/hw_rome.c\",\n        \"src/hw_ar3k.c\",\n        \"src/bt_vendor_persist.cpp\",\n    ],\n\n    include_dirs: [\n        \"packages/modules/Bluetooth/system/hci/include\",\n    ],\n\n    local_include_dirs: [\n        \"include\"\n    ],\n\n    header_libs: [\n        \"generated_kernel_headers\",\n        \"libutils_headers\",\n    ],\n\n    shared_libs: [\n        \"libcutils\",\n        \"libdl\",\n        \"liblog\",\n    ],\n}\n".encode("utf-8")
POST = PRE.replace(b'        "-DBT_NV_SUPPORT",\n        "-DBT_NV_SUPPORT_DL",',
                   b'        "-DUSE_OLD_WCNSS_FILTER",')


class BluetoothPostimageTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.top = Path(self.temp.name).resolve()
        self.repo = self.top / "hardware/qcom-caf/bt"
        self.path = self.repo / "libbt-vendor/Android.bp"
        self.path.parent.mkdir(parents=True)
        self.path.write_bytes(PRE)
        self.env = fixture_env()
        self.git("init", "-q")
        self.git("add", "libbt-vendor/Android.bp")
        self.commit("neutral public preimage")
        self.pin = self.git("rev-parse", "HEAD").decode("ascii").strip()
        self.verify = GUARD["verify_bt_postimage"]

    def git(self, *args):
        return subprocess.check_output(["git", "-C", str(self.repo), *args],
                                       env=self.env)

    def commit(self, msg):
        self.git("-c", "user.name=fixture", "-c", "user.email=fixture@example.invalid",
                 "-c", "commit.gpgsign=false", "-c", "core.hooksPath=/dev/null",
                 "commit", "-qm", msg)

    def check(self, pin=None):
        # The CLI always uses the real pinned commit; only the disposable
        # fixture substitutes its local commit with the exact donor bytes.
        with patch.dict(self.verify.__globals__, {"BT_PIN": pin or self.pin}):
            self.verify(self.top)

    def test_exact_dirty_and_committed_postimage(self):
        self.path.write_bytes(POST)
        self.check()
        self.assertEqual(self.path.read_bytes(), POST)
        self.git("add", "libbt-vendor/Android.bp")
        self.commit("neutral existing donor change")
        self.check()
        self.assertEqual(self.path.read_bytes(), POST)

    def test_unpatched_and_modified_postimages_are_rejected(self):
        for data in (PRE, POST + b"\n", POST.replace(b"USE_OLD_WCNSS_FILTER",
                                                    b"OTHER_FILTER")):
            with self.subTest(data_length=len(data)):
                self.path.write_bytes(data)
                with self.assertRaisesRegex(ValueError, "Bluetooth postimage"):
                    self.check()
                self.assertEqual(self.path.read_bytes(), data)

    def test_wrong_pin_is_rejected(self):
        self.path.write_bytes(POST)
        with self.assertRaisesRegex(ValueError, "Bluetooth source pin"):
            self.check("1" * 40)

    def test_symlinked_source_is_rejected(self):
        elsewhere = self.top / "same-bytes"
        elsewhere.write_bytes(POST)
        self.path.unlink()
        self.path.symlink_to(elsewhere)
        with self.assertRaisesRegex(ValueError, "Bluetooth source path"):
            self.check()
        self.assertEqual(elsewhere.read_bytes(), POST)

    def test_nonordinary_pinned_preimage_is_rejected(self):
        self.path.write_bytes(PRE + b"\n")
        self.git("add", "libbt-vendor/Android.bp")
        self.commit("different preimage")
        fake_pin = self.git("rev-parse", "HEAD").decode("ascii").strip()
        self.path.write_bytes(POST)
        with self.assertRaisesRegex(ValueError, "Bluetooth source preimage"):
            self.check(fake_pin)


if __name__ == "__main__":
    unittest.main()
