"""Runs the firmware tests that work on a PC. Needs g++ (skipped without it)."""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).parent
GXX = shutil.which("g++")


@unittest.skipIf(GXX is None, "needs g++")
class FirmwareTest(unittest.TestCase):
    def test_body_reader(self):
        # g++'s own folder first, so on Windows it finds its own DLLs.
        env = {**os.environ, "PATH": str(Path(GXX).parent) + os.pathsep + os.environ["PATH"]}
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / "test.exe"
            build = subprocess.run([GXX, "-std=c++17", "-Wall", "-Werror", "-o", str(exe), str(HERE / "body_reader_test.cpp")],
                                   env=env, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], env=env, capture_output=True, text=True, timeout=30)
        self.assertEqual(run.stdout.strip(), "ok")


if __name__ == "__main__":
    unittest.main()
