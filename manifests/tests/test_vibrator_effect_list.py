"""Offline regression for the selected vendor adapter's one non-actuating query."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

PIN = "17defbdde35213d2fe2cb64815b128b0b690b10f"
FILE = Path("vibrator/aidl-legacy/Vibrator.cpp")
APPLY = Path(__file__).resolve().parents[1] / "apply-vibrator-effect-list.py"
DONOR = os.environ.get("TALKMAN_TEST_VIBRATOR_GIT")


def exercise(source, work):
    # Compile the actual method text in isolation. Only the status type and enum are
    # stand-ins; vector is real. Never construct the production service or load a HAL.
    text = source.read_text()
    start = text.index("ndk::ScopedAStatus Vibrator::getSupportedEffects(")
    end = text.index("\n}", start) + len("\n}")
    code = r"""
#include <vector>
enum class Effect { CLICK, TICK };
enum { EX_UNSUPPORTED_OPERATION = -7 };
namespace ndk {
struct ScopedAStatus {
    int code;
    static ScopedAStatus ok() { return {0}; }
    static ScopedAStatus fromExceptionCode(int e) { return {e}; }
}; }
struct Vibrator { ndk::ScopedAStatus getSupportedEffects(std::vector<Effect>*); };
""" + text[start:end] + r"""
int main() {
    Vibrator v;
    std::vector<Effect> list{Effect::CLICK, Effect::TICK};
    if (v.getSupportedEffects(&list).code != 0 || !list.empty()) return 1;
    if (v.getSupportedEffects(&list).code != 0 || !list.empty()) return 2;
}
"""
    cpp, binary = work / "query.cpp", work / "query"
    cpp.write_text(code)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra",
                    "-Werror", str(cpp), "-o", str(binary)], check=True)
    return subprocess.run([binary], check=False).returncode


@unittest.skipUnless(DONOR, "set TALKMAN_TEST_VIBRATOR_GIT to the pinned lineage interfaces repo")
class VibratorEffectList(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.work = Path(tmp.name)
        self.root = self.work / "interfaces"
        subprocess.run(["git", "clone", "-q", "--shared", "--no-checkout", DONOR,
                        self.root], check=True)
        subprocess.run(["git", "-C", self.root, "checkout", "-q", "--detach", PIN], check=True)

    def apply(self, *args):
        return subprocess.run([sys.executable, APPLY, self.root, *args],
                              capture_output=True, text=True, timeout=10)

    def test_real_query_before_after_and_rerun(self):
        self.assertEqual(exercise(self.root / FILE, self.work), 1)
        result = self.apply()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("applied", result.stdout)
        self.assertEqual(exercise(self.root / FILE, self.work), 0)
        again = self.apply()
        self.assertEqual(again.returncode, 0, again.stderr)
        self.assertIn("already applied", again.stdout)
        names = subprocess.check_output(["git", "-C", self.root, "diff", "--name-only"], text=True)
        self.assertEqual(names.strip(), str(FILE))

    def test_refuse_local_edit_even_in_latest_mode(self):
        p = self.root / FILE
        p.write_text(p.read_text() + "// owner edit\n")
        original = p.read_bytes()
        for args in ([], ["--latest"]):
            self.assertNotEqual(self.apply(*args).returncode, 0)
            self.assertEqual(p.read_bytes(), original)

    def test_latest_other_commit_is_not_patched(self):
        subprocess.run(["git", "-C", self.root, "-c", "user.name=Test", "-c",
                        "user.email=test@example.invalid", "commit", "-q", "--allow-empty",
                        "-m", "unreviewed later revision"], check=True)
        expected = (self.root / FILE).read_bytes()
        result = self.apply("--latest")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("skipped", result.stdout)
        self.assertEqual((self.root / FILE).read_bytes(), expected)
        self.assertNotEqual(self.apply().returncode, 0)


if __name__ == "__main__":
    unittest.main()
