#!/usr/bin/env python3
"""Behaviour of CitymanKeyHandler with the camera key patch of the clark family.

Needs javac, git and a checkout of the pinned CitymanParts (manifests/talkman.xml):
TALKMAN_TEST_CITYMANPARTS=/path/to/CitymanParts. Skipped without it.
"""
import importlib.util
import os
import pathlib
import shutil
import subprocess
import tempfile
import unittest

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent.parent
PATCHES = ROOT / "camera-clark/patches/packages/apps/CitymanParts"
PARTS = os.environ.get("TALKMAN_TEST_CITYMANPARTS")

spec = importlib.util.spec_from_file_location("stubs", HERE / "camera_key/stubs.py")
stubs = importlib.util.module_from_spec(spec)
spec.loader.exec_module(stubs)


@unittest.skipUnless(PARTS and shutil.which("javac"), "TALKMAN_TEST_CITYMANPARTS or javac missing")
class CameraKeyTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        top = pathlib.Path(cls.tmp.name)
        shutil.copytree(pathlib.Path(PARTS) / "keyhandler", top / "parts/keyhandler")
        subprocess.run(["git", "init", "-q"], cwd=top / "parts", check=True)
        for patch in sorted(PATCHES.glob("*.patch")):
            subprocess.run(["git", "apply", str(patch)], cwd=top / "parts", check=True)
        for name, body in stubs.STUBS.items():
            package, _, _ = name.rpartition(".")
            path = top / "stubs" / (name.replace(".", "/") + ".java")
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("package %s;\n%s\n" % (package, body))
        sources = [str(p) for p in top.rglob("*.java")] + [str(HERE / "camera_key/Host.java")]
        subprocess.run(["javac", "-d", str(top / "out"), *sources], check=True)
        cls.results = {}
        for windows in ("false", "true"):
            out = subprocess.run(
                ["java", "-Dro.config.talkman_camera_key_windows=" + windows,
                 "-cp", str(top / "out"), "Host"],
                check=True, capture_output=True, text=True).stdout
            cls.results[windows] = dict(line.split(" ", 1) for line in out.splitlines())

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def check(self, windows, expected):
        for name, line in expected.items():
            with self.subTest(windows=windows, scenario=name):
                self.assertEqual(self.results[windows][name], line)

    def test_lineage_19_behaviour(self):
        self.check("true", {
            "unlocked": "press=still at999=still total=still down=false up=false vib=0",
            "unlockedHeld": "press=still at999=still total=still down=false up=false vib=0",
            "lockedShort": "press= at999= total= down=false up=false vib=0",
            "lockedHeld": "press= at999= total=secure down=false up=false vib=0",
            "offShort": "press= at999= total= down=false up=false vib=0",
            "offHeld": "press= at999= total=secure down=false up=false vib=0",
            "offUnlockedHeld": "press= at999= total=still down=false up=false vib=0",
            "cameraFront": "press= at999= total= down=true up=true vib=0",
            # the screen is off, so the app does not get the key: hold starts it
            "cameraFrontScreenOff": "press= at999= total=secure down=false up=false vib=0",
            "longActionShortPress": "press= at999= total=still down=false up=false vib=0",
            "screenOff": "total=",
        })

    def test_without_property_unchanged(self):
        self.check("false", {
            "unlocked": "press= at999= total=still down=false up=false vib=0",
            # 800 ms in the unpatched handler
            "lockedShort": "press= at999=secure total=secure down=false up=false vib=1",
            "offShort": "press= at999= total= down=false up=false vib=0",
            "cameraFront": "press= at999= total= down=true up=true vib=0",
            "screenOff": "total=main",
        })


if __name__ == "__main__":
    unittest.main()
