"""Independent RAM replay policy only; no crypto, radio, persistence or firmware."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class ReplayWindow(unittest.TestCase):
    def test_boundaries_and_reference_model(self):
        cxx = shutil.which('g++')
        if not cxx:
            self.skipTest('g++ unavailable')
        flags = ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-fno-exceptions', '-fno-rtti']
        if os.environ.get('GERMES_REPLAY_SANITIZE') == '1':
            flags += ['-O1', '-g', '-fno-pie', '-no-pie', '-fno-omit-frame-pointer',
                      '-fsanitize=address,undefined']
        with tempfile.TemporaryDirectory(prefix='gm-replay-') as tmp:
            binary = str(Path(tmp) / 'replay')
            subprocess.run([cxx, *flags, '-I', str(ROOT / 'src'),
                            str(ROOT / 'tools/tests/fixtures/replay/window.cpp'), '-o', binary], check=True)
            subprocess.run([binary], check=True)


if __name__ == '__main__':
    unittest.main()
