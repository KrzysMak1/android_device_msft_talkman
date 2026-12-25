import unittest
from disk_window import analyze, parse

BASE = "179 0 mmcblk0 100 20 1000 500 200 30 2000 800 0 600 1200\n"
END = "179 0 mmcblk0 110 21 3048 550 205 31 3024 825 0 700 1500\n"

class WindowTests(unittest.TestCase):
    def analyze(self, before=BASE, after=END, seconds=2, enabled=True):
        return analyze(before, after, "mmcblk0", seconds, enabled)

    def test_selected_counters_and_units(self):
        r = self.analyze()
        self.assertEqual(r["read_iops"], 5)
        self.assertEqual(r["write_iops"], 2.5)
        self.assertEqual(r["read_mib_s"], 0.5)
        self.assertEqual(r["write_mib_s"], 0.25)
        self.assertEqual(r["read_mean_ms"], 5)
        self.assertEqual(r["write_mean_ms"], 5)
        self.assertEqual(r["busy_percent"], 5)
        self.assertEqual(r["mean_queue_depth"], 0.15)

    def test_no_activity_is_not_zero_latency(self):
        r = self.analyze(after=BASE)
        self.assertIsNone(r["read_mean_ms"])
        self.assertIsNone(r["write_mean_ms"])

    def test_does_not_sum_partition_or_dm(self):
        r = self.analyze(before=BASE + BASE.replace("179 0 mmcblk0", "179 1 mmcblk0p1"))
        self.assertEqual(r["read_iops"], 5)

    def test_duplicate_and_missing(self):
        for text in (BASE + BASE, BASE.replace("mmcblk0", "mmcblk1")):
            with self.assertRaises(ValueError):
                parse(text, "mmcblk0")

    def test_invalid_window(self):
        for kwargs in ({"enabled":False}, {"seconds":0}, {"seconds":float("inf")}, {"after":END.replace("179 0", "179 1")}, {"after":BASE.replace("100 20", "99 20")}, {"after":END.replace("825 0", "825 2")}, {"after":END.replace("700 1500", "700 1100")}):
            with self.subTest(kwargs=kwargs), self.assertRaises(ValueError):
                self.analyze(**kwargs)

    def test_parse_rejects_bad_counter_and_schema(self):
        for text in (BASE.replace("100 20", "-1 20"), BASE.replace("100 20", "x 20"), BASE.replace(" 1200", ""), BASE.rstrip()+" 0\n"):
            with self.assertRaises(ValueError):
                parse(text, "mmcblk0")

if __name__ == "__main__":
    unittest.main()
