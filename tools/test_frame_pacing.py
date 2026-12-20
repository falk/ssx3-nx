"""Check pacing summaries against known frame sequences."""

import unittest

from frame_pacing import headroom, intervals, report


def block(values):
    return "[PACE] present us " + " ".join(map(str, values))


class FramePacingTest(unittest.TestCase):
    def test_even(self):
        samples = [16667, 16666, 16667] * 20
        result = report(intervals([block(samples)]))
        self.assertIn("60.000 FPS", result)
        self.assertIn("p99 16.667 ms", result)
        self.assertIn(" 0 outside", result)

    def test_jitter_at_sixty(self):
        result = report([8333, 25000, 8334, 25000, 8333, 25000] * 10)
        self.assertIn("60.000 FPS", result)
        self.assertIn("p95 25.000 ms", result)
        self.assertIn(" 60 outside", result)
        self.assertIn(" 30 at least 25 ms", result)

    def test_spike_thresholds(self):
        result = report([19999, 20000, 20001, 24999, 25000])
        self.assertIn("3 over 20 ms, 1 at least 25 ms", result)

    def test_race_window(self):
        lines = [block([33333] * 60), "[AUTONAV] t=32009 briefing: a:200",
                 block([20000] * 60), block([16667] * 60)]
        self.assertEqual(list(intervals(lines, race=True)), [16667] * 60)
        with self.assertRaisesRegex(ValueError, "briefing"):
            list(intervals(lines[:1], race=True))

    def test_draw_filter(self):
        paired = "[DRAWS] " + "899 900 901 " * 20 + block([15000, 17500, 18000] * 20)
        lines = ["briefing: a:200", paired, paired]
        self.assertEqual(list(intervals(lines, True, 900)), [17500, 18000] * 20)
        self.assertEqual(list(intervals(lines, True)), [15000, 17500, 18000] * 20)
        for prefix in ("", "[DRAWS] 100 ", "[DRAWS] " + "1 " * 59 + "bad "):
            with self.assertRaisesRegex(ValueError, "draw counts"):
                list(intervals([prefix + block([15000] * 60)], min_draws=1))

    def test_headroom(self):
        lines = ["per frame U 20 R 30", "briefing: a:200",
                 "GPU span avg 5.5 max 13.0 ms", "GPU span avg 6.5 max 9.0 ms"]
        with self.assertRaisesRegex(ValueError, "split"):
            headroom(lines, race=True)
        result = headroom(lines + [f"per frame U {i} R 4" for i in range(10)], race=True)
        self.assertIn("p90 12.0 ms", result)
        self.assertIn("4.7 ms spare", result)
        self.assertIn("mean 6.00 ms", result)
        self.assertIn("peak 13.00 ms", result)
        self.assertIn("33.3 ms over budget", headroom(lines))

    def test_draw_counts(self):
        lines = ["per frame U 4 R 10",
                 "[DEKO] 30 frames, avg ms fence 0, 300 draws, generic VS 0 FS 0, GPU span avg 5 max 8 ms",
                 "[DEKO] 60 frames, avg ms fence 0, 600 draws, generic VS 0 FS 0, GPU span avg 6 max 9 ms, "
                 "raw 300 draws 400 KiB max 2 KiB fail 0 merged 300"]
        self.assertIn("13.3 incoming, 10.0 submitted (25.0% merged)", headroom(lines))

    def test_bad_trace(self):
        for tail in ([], [0], [-4], ["bad"], [1, 2]):
            with self.assertRaisesRegex(ValueError, "line 2"):
                list(intervals(["other", block([16667] * 59 + tail)]))
        with self.assertRaisesRegex(ValueError, "no complete"):
            report([])


if __name__ == "__main__":
    unittest.main()
