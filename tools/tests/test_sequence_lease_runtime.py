"""Sequence policy with a simulated durable store, not real persistence/crypto."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]


class SequenceLease(unittest.TestCase):
    def test_lease_model_and_failures(self):
        cxx = shutil.which('g++')
        if not cxx:
            self.skipTest('g++ unavailable')
        flags = ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-fno-exceptions', '-fno-rtti']
        if os.environ.get('HORIZON_SEQUENCE_SANITIZE') == '1':
            flags += ['-O1', '-g', '-fno-pie', '-no-pie', '-fno-omit-frame-pointer',
                      '-fsanitize=address,undefined']
        with tempfile.TemporaryDirectory(prefix='gm-sequence-') as tmp:
            for suite in ('lease', 'record'):
                binary = str(Path(tmp) / suite)
                subprocess.run([cxx, *flags, '-I', str(ROOT / 'src'),
                                str(ROOT / f'tools/tests/fixtures/sequence/{suite}.cpp'), '-o', binary], check=True)
                subprocess.run([binary], check=True)


if __name__ == '__main__':
    unittest.main()
