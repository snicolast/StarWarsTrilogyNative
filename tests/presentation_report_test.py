"""Regression cases for one-to-many scene, window image and present IDs."""
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from presentation_report import GPU, join, legacy


def present(n, pid=0):
    return dict(image=n, frame=42, serial=7, present_id=pid, rendered=1, interp_ppm=500000)


def gpu(n, value):
    return dict(image=n, frame=42, serial=7, width=1280, height=720,
                gpu_valid=int(value is not None), **{k: value or 0 for k in GPU})


class PresentationTest(unittest.TestCase):
    def test_repeated_scene_without_present_ids(self):
        rows = list(join([present(1), present(2)], [gpu(2, 30), gpu(1, 10)], []))
        self.assertEqual([r["gpu_ns"] for r in rows], [10, 30])
        self.assertTrue(all(r["wait_ok"] is None for r in rows))

    def test_invalid_and_unresolved_are_distinct(self):
        rows = list(join([present(1), present(2)], [gpu(1, None)], []))
        self.assertEqual([r["gpu_valid"] for r in rows], [0, None])
        self.assertTrue(all(r.get("gpu_ns") is None for r in rows))

    def test_bad_join(self):
        for samples in ([gpu(2, 1)], [gpu(1, 1), gpu(1, 2)],
                        [dict(gpu(1, 1), serial=8)], [dict(gpu(1, 1), frame=43)]):
            with self.assertRaises(ValueError):
                list(join([present(1)], samples, []))

    def test_menu_and_failed_wait(self):
        menu = dict(present(1, 10), rendered=0)
        rows = list(join([menu, present(2, 11)], [gpu(2, 42)],
                         [dict(present_id=11, ok=0, returned_ns=99)]))
        self.assertEqual([r["wait_ok"] for r in rows], [None, 0])
        self.assertEqual([r.get("gpu_ns") for r in rows], [None, 42])

    def test_frame_log(self):
        with tempfile.TemporaryDirectory() as tmp:
            log = Path(tmp) / "frames.log"
            def p(pid):
                return f"P {pid} 1.1 1.2 1.0 0.50 42 43 1.2 1 1 0.3 0 0.5 0.2 1.2 0.1 2.2 0.0\n"
            log.write_text("S 3 1.2\n" + p(3) + p(4) + p(4) + "S 4 1.3\n" + p(5) + "S 5 1.3\nS 5 1.4\n")
            rows = list(legacy(log))
            self.assertEqual([r["wait_ok"] for r in rows], [1, None, None, None])
            self.assertEqual(rows[0]["wait_returned_ns"], 1_200_000_000)
            self.assertEqual(rows[0]["record_ns"], 1_200_000)
            self.assertTrue(all(r["gpu_valid"] is None for r in rows))
            log.write_text("P 12 1\n")
            with self.assertRaises(ValueError):
                list(legacy(log))


if __name__ == "__main__":
    unittest.main()
