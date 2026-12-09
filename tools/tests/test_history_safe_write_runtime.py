"""Checked history replacement with injected failures; simulated FS, no hardware."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
FIX = ROOT / 'tools/tests/fixtures/radio_boundary/persistence'


class HistorySafeWrite(unittest.TestCase):
    def test_checked_history_replacement(self):
        cxx = shutil.which('g++')
        if not cxx:
            self.skipTest('g++ unavailable')
        flags = ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-DARCH_PORTDUINO',
                 '-DARDUINO_ARCH_ESP32', '-DHORIZON_PANEL_70']
        if os.environ.get('HORIZON_CHAT_SANITIZE') == '1':
            flags += ['-O1', '-g', '-fno-pie', '-no-pie', '-fsanitize=address,undefined',
                      '-fno-omit-frame-pointer']
        with tempfile.TemporaryDirectory() as tmp:
            binary = str(Path(tmp) / 'lengths')
            subprocess.run([cxx, *flags, '-I', str(FIX), '-I', str(ROOT / 'src'),
                            str(ROOT / 'src/horizon/HorizonStore.cpp'),
                            str(ROOT / 'src/horizon/HorizonStrings.cpp'),
                            str(FIX / 'history_safe_write.cpp'), '-o', binary], check=True)
            subprocess.run([binary], check=True)


if __name__ == '__main__':
    unittest.main()
