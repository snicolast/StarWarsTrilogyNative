"""Run the synthetic mesh/motion parity test with and without scene profiling."""
import csv
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest


STAGES = ("walk_ns", "world_track_ns", "viewport_sort_ns", "letterbox_ns", "hud_ns",
          "texture_pack_ns", "pair_copies_ns", "rigid_ns", "link_vertices_ns", "post_other_ns")


class SceneProfileTest(unittest.TestCase):
    def capture(self, prefix, detail):
        # Each process opens its CSV only once. Keep parallel CTest runs independent.
        env = {k: v for k, v in os.environ.items() if not k.startswith("NICO_R3D_")}
        if prefix is not None:
            env["NICO_R3D_PROFILE"] = prefix
        if detail:
            env["NICO_R3D_PROFILE_VERTICES"] = "1"
        with TemporaryDirectory() as tmp:
            subprocess.run([*self.command, "--mesh-motion"], check=True, cwd=tmp, env=env)
            if not prefix:
                self.assertFalse(list(Path(tmp).glob("*.csv")))
                return
            with (Path(tmp) / (prefix + ".scene.csv")).open(encoding="ascii", newline="") as f:
                return [{k: int(v) for k, v in row.items()} for row in csv.DictReader(f)]

    def test_disabled(self):
        self.capture(None, False)
        self.capture("", True)

    def test_profiles(self):
        for detail in (False, True):
            with self.subTest(detail=detail):
                rows = self.capture("swt", detail)
                # Three builders on the same frame, plus a final RAM-only scene.
                expected = [(frame, mode) for frame in (1, 2, 3) for mode in (0, 2, 1)] + [(4, 2)]
                self.assertEqual([(r["frame"], r["mode"]) for r in rows], expected)
                for r in rows:
                    self.assertEqual(r["build_ns"], sum(r[k] for k in STAGES))
                    self.assertLessEqual(r["models_ns"], r["walk_ns"])
                    self.assertLessEqual(r["vertex_ns"], r["models_ns"])
                    self.assertEqual(r["vertex_blocks"], 4 if detail else 0)
                    if not detail:
                        self.assertEqual(r["vertex_ns"], 0)
                    self.assertEqual((r["instances"], r["vertices"], r["backs"]), (2, 12, 6))
                    cached = r["mode"] != 0 and r["frame"] != 4
                    self.assertEqual((r["cached"], r["unique_meshes"], r["repeated"]),
                                     (2, 1, 1) if cached else (0, 0, 0))
                    self.assertEqual(r["ram"], 2 if r["frame"] == 4 else 0)
                    self.assertEqual(r["checked"], 2 if r["mode"] == 1 else 0)
                    self.assertEqual(r["mismatches"], 0)


if __name__ == "__main__":
    # CMake may prepend the toolchain's emulator to the executable path.
    SceneProfileTest.command = sys.argv[1:]
    unittest.main(argv=sys.argv[:1])
