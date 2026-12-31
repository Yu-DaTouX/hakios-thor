"""Regression tests for gesture frame summaries."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


class FrameSummary(unittest.TestCase):
    def check_log(self, text):
        script = Path(__file__).with_name("frames-ios.py")
        with tempfile.TemporaryDirectory() as tmp:
            log = Path(tmp) / "test.log"
            log.write_text(text)
            return subprocess.run(
                [sys.executable, str(script), str(log)],
                capture_output=True, text=True,
            )

    def summarize(self, gestures, frames):
        text = "".join(f"tl: p 1 0 0 0 0 {down}\ntl: p 3 0 0 0 0 {up}\n"
                       for down, up in gestures)
        text += "".join(f"tl: v {i} 0 0 0 {t - 500} 0 {t}\n"
                        for i, t in enumerate(frames))
        result = self.check_log(text)
        self.assertEqual(result.returncode, 0, result.stderr)
        return result.stdout

    def test_overlap_counts_slow_frame_once(self):
        # The first tail extends to 450 ms, the second gesture starts at 400 ms.
        output = self.summarize([(100000, 150000), (400000, 500000)],
                                [390000, 405000, 445000, 460000])
        self.assertEqual(output.count("frames   3 "), 2)
        self.assertIn("all gestures: 3 intervals, median 15.0 ms", output)
        self.assertIn("over18ms 33%", output)

    def test_disjoint_windows_do_not_bridge_the_gap(self):
        output = self.summarize([(100000, 150000), (600000, 650000)],
                                [110000, 125000, 610000, 625000])
        self.assertIn("all gestures: 2 intervals, median 15.0 ms", output)
        self.assertIn("over18ms 0%", output)

    def test_no_adjacent_frames(self):
        output = self.summarize([(100000, 150000)], [120000])
        self.assertNotIn("all gestures:", output)


if __name__ == "__main__":
    unittest.main()
