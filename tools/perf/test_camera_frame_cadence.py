import unittest

from camera_frame_cadence import summarize


def meta(frame, driver_frame, sensor, driver, token="trial", camera=0, valid=1):
    return ("12-26 13:15:17.999 100 200 I QCamera: FRAME_META "
            f"token={token} camera={camera} requestFrame={frame} requestValid={valid} "
            f"driverFrame={driver_frame} captureTimestampNs={sensor} "
            f"driverTimestampNs={driver} urgentFrame=0 urgentValid=0\n")


def frames(period, count=41, token="trial", camera=0):
    return [meta(i, i + 100, 1000000000 + period * i, 9000000000 + period * i,
                 token=token, camera=camera) for i in range(count)]


class FrameCadenceTest(unittest.TestCase):
    def test_full_and_binned_reference_cadence(self):
        for period in (50_000_000, 33_333_333):
            with self.subTest(period=period):
                data = summarize(frames(period), "trial", 0)
                self.assertEqual(data["sensor_cadence"]["intervals"], 40)
                self.assertAlmostEqual(data["sensor_cadence"]["median_interval_fps"], 1e9 / period)
                self.assertEqual(data["driver_cadence"]["median_ms"], period / 1e6)

    def test_distinct_clocks_not_subtracted(self):
        data = summarize([meta(1, 200, 1_000_000_000, 4_000_000_000),
                          meta(2, 201, 1_030_000_000, 4_040_000_000)], "trial", 0)
        self.assertEqual(data["sensor_cadence"]["median_ms"], 30)
        self.assertEqual(data["driver_cadence"]["median_ms"], 40)

    def test_isolate_token_and_camera(self):
        data = summarize(frames(50_000_000) + frames(33_333_333, token="other")
                         + frames(33_333_333, camera=1), "trial", 0)
        self.assertEqual(data["metadata_records"], 41)
        self.assertEqual(data["sensor_cadence"]["median_interval_fps"], 20)

    def test_ordinary_dropped_observations(self):
        seq = frames(50_000_000)
        del seq[10]
        data = summarize(seq, "trial", 0)
        self.assertEqual(data["gap_intervals"], 1)
        self.assertEqual(data["unobserved_request_numbers"], 1)
        self.assertEqual(data["sensor_cadence"]["intervals"], 38)
        self.assertEqual(data["sensor_cadence"]["median_interval_fps"], 20)

    def test_exact_duplicate(self):
        seq = frames(50_000_000)
        seq.insert(12, seq[11])
        data = summarize(seq, "trial", 0)
        self.assertEqual(data["exact_duplicate_records"], 1)
        self.assertEqual(data["sensor_cadence"]["intervals"], 40)

    def test_empty_and_one(self):
        for seq in ([], frames(50_000_000, 1)):
            data = summarize(seq, "trial", 0)
            self.assertIsNone(data["sensor_cadence"]["median_interval_fps"])

    def test_session_boundary_excluded(self):
        data = summarize(frames(50_000_000, 4) + frames(50_000_000, 4), "trial", 0)
        self.assertEqual(data["discontinuities"], 1)
        self.assertEqual(data["sensor_cadence"]["intervals"], 6)

    def test_metadata_without_request_association(self):
        seq = frames(50_000_000, 5)
        seq[2] = meta(2, 102, 1_100_000_000, 9_100_000_000, valid=0)
        data = summarize(seq, "trial", 0)
        self.assertEqual(data["invalid_records"], 1)
        self.assertEqual(data["sensor_cadence"]["intervals"], 2)

    def test_p95_observed_jitter(self):
        seq = [meta(0, 0, 1_000_000_000, 2_000_000_000)]
        sensor, driver = 1_000_000_000, 2_000_000_000
        for i in range(1, 21):
            sensor += 40_000_000 if i >= 19 else 33_000_000
            driver += 33_000_000
            seq.append(meta(i, i, sensor, driver))
        data = summarize(seq, "trial", 0)
        self.assertEqual(data["sensor_cadence"]["median_ms"], 33)
        self.assertEqual(data["sensor_cadence"]["p95_ms"], 40)


if __name__ == "__main__":
    unittest.main()
