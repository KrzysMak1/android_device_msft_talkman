#!/usr/bin/env python3
"""Offline tests: build metadata only; no modem or implementation sources."""

from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

TOOL = Path(__file__).resolve().parents[1] / "check-ril-module-declarations.py"
RECIPE = Path("kernel/mmo/msm8994/tools/cityman-ril/Android.mk")
EXPECTED = {
    "libcityman_ds_target": "BUILD_SHARED_LIBRARY",
    "libcityman_ril_init": "BUILD_SHARED_LIBRARY",
    "cityman-uim-bootstrap": "BUILD_EXECUTABLE",
    "cityman-ims-profile": "BUILD_EXECUTABLE",
}


def declaration(name, kind):
    return f"include $(CLEAR_VARS)\nLOCAL_MODULE := {name}\ninclude $({kind})\n"


class RilDeclarations(unittest.TestCase):
    def run_check(self, text=None):
        with tempfile.TemporaryDirectory() as work:
            if text is not None:
                path = Path(work) / RECIPE
                path.parent.mkdir(parents=True)
                path.write_text(text)
            return subprocess.run([sys.executable, str(TOOL), work], text=True,
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT)

    def test_exact_declarations(self):
        result = self.run_check("".join(declaration(n, k) for n, k in EXPECTED.items()))
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertIn("4 declarations", result.stdout)
        for name in EXPECTED:
            self.assertIn(name, result.stdout)

    def test_no_producer_path(self):
        result = self.run_check()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(str(RECIPE), result.stdout)
        self.assertIn("github.com/giannoccarol", result.stdout)
        for name in EXPECTED:
            self.assertIn(name, result.stdout)

    def test_missing_and_wrong_kind(self):
        text = declaration("libcityman_ds_target", "BUILD_EXECUTABLE")
        text += "# " + declaration("cityman-uim-bootstrap", "BUILD_EXECUTABLE").replace("\n", "\n# ")
        result = self.run_check(text)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("libcityman_ds_target", result.stdout)
        self.assertIn("BUILD_SHARED_LIBRARY", result.stdout)
        self.assertIn("missing: cityman-uim-bootstrap", result.stdout)

    def test_duplicate_or_conditional_does_not_pass(self):
        text = "".join(declaration(n, k) for n, k in EXPECTED.items())
        extra = declaration("cityman-ims-profile", "BUILD_EXECUTABLE")
        for invalid in [text + extra, "ifeq (a,b)\n" + text + "endif\n"]:
            with self.subTest(invalid=invalid):
                self.assertNotEqual(self.run_check(invalid).returncode, 0)

    def test_device_product_still_selects_the_modules(self):
        text = (TOOL.parents[1] / "device.mk").read_text().replace("\\\n", " ")
        packages = {name for line in text.splitlines() if line.startswith("PRODUCT_PACKAGES +=")
                    for name in line.partition("+=")[2].partition("#")[0].split()}
        self.assertTrue({"libcityman_ds_target", "libcityman_ril_init",
                         "talkman-uim-activate"} <= packages)
        self.assertFalse({"cityman-uim-bootstrap", "cityman-ims-profile"} & packages)


if __name__ == "__main__":
    unittest.main()
