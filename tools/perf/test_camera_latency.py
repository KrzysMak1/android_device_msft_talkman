import io
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

import camera_latency as cl


class Measurements(unittest.TestCase):
    def read(self, csv):
        return cl.read_capture_timings(io.StringIO(csv))

    def test_independent_milestones(self):
        samples = self.read("shutter_ms,preview_ms,file_ms\n100,130,200\n1000,1300,1100\n")
        report = cl.summarize(samples)
        self.assertEqual(report["preview_return"], {"n": 2, "median_ms": 165, "p95_ms": 300})
        self.assertEqual(report["file_ready"], {"n": 2, "median_ms": 100, "p95_ms": 100})
        self.assertEqual(report["both_ready"]["p95_ms"], 300)

    def test_incomplete_counted_not_invented(self):
        samples = self.read("shutter_ms,preview_ms,file_ms\n100,150,\n200,,250\n300,,\n")
        report = cl.summarize(samples)
        self.assertEqual(report["attempts"], 3)
        self.assertEqual(report["preview_return"]["n"], 1)
        self.assertEqual(report["file_ready"]["n"], 1)
        self.assertEqual(report["both_ready"], {"n": 0, "median_ms": None, "p95_ms": None})

    def test_reject_invalid_timestamps(self):
        for row in ("1,0,2", "1,nan,2", "1,2,inf", "1,1e308,2", "-1,2,3", ",2,3", "1,2,3,4"):
            with self.subTest(row=row), self.assertRaises(ValueError):
                self.read("shutter_ms,preview_ms,file_ms\n" + row + "\n")

    def test_exact_numeric_header_no_personal_fields(self):
        with self.assertRaises(ValueError):
            self.read("shutter_ms,preview_ms,file_ms,path\n1,2,3,x\n")

    def test_nearest_rank_p95(self):
        rows = "".join("0,%d,%d\n" % (i, i) for i in range(1, 21))
        report = cl.summarize(self.read("shutter_ms,preview_ms,file_ms\n" + rows))
        self.assertEqual(report["file_ready"]["p95_ms"], 19)
        self.assertEqual(report["file_ready"]["median_ms"], 10.5)

    def test_empty_input(self):
        with self.assertRaises(ValueError):
            self.read("shutter_ms,preview_ms,file_ms\n")

    def test_remains_neutral_when_failures_differ(self):
        a = cl.summarize(self.read("shutter_ms,preview_ms,file_ms\n0,100,200\n"))
        b = cl.summarize(self.read("shutter_ms,preview_ms,file_ms\n0,50,100\n0,,\n"))
        d = cl.compare(a, b)
        self.assertIsNone(d["file_ready"]["delta_median_ms"])
        self.assertEqual(d["file_ready"]["reason"], "incomplete samples")

    def test_cli_outputs_aggregates_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            sample = Path(tmp) / "sample.csv"
            sample.write_text("shutter_ms,preview_ms,file_ms\n0,100,200\n")
            script = Path(__file__).with_name("camera_latency.py")
            result = subprocess.run([sys.executable, str(script), str(sample), str(sample)],
                                    text=True, capture_output=True, check=True)
            data = json.loads(result.stdout)
            self.assertEqual(data["difference"]["file_ready"]["delta_median_ms"], 0)
            self.assertNotIn(str(sample), result.stdout)

    def test_cli_invalid_input_not_echoed(self):
        with tempfile.TemporaryDirectory() as tmp:
            sample = Path(tmp) / "sample.csv"
            sample.write_text("shutter_ms,preview_ms,file_ms\nPRIVATE,100,200\n")
            script = Path(__file__).with_name("camera_latency.py")
            result = subprocess.run([sys.executable, str(script), str(sample)],
                                    text=True, capture_output=True)
            self.assertEqual(result.returncode, 2)
            self.assertNotIn("PRIVATE", result.stderr)
