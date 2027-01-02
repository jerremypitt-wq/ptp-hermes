"""Connect real native policy cores with FAKE storage, verifier and medium."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]


class NativeIntegration(unittest.TestCase):
    def test_two_nodes(self):
        cxx = shutil.which('g++')
        if not cxx:
            self.skipTest('g++ unavailable')
        flags = ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-fno-exceptions', '-fno-rtti']
        if os.environ.get('HORIZON_INTEGRATION_SANITIZE') == '1':
            flags += ['-O1', '-g', '-fno-pie', '-no-pie', '-fno-omit-frame-pointer',
                      '-fsanitize=address,undefined']
        with tempfile.TemporaryDirectory(prefix='gm-two-nodes-') as tmp:
            binary = str(Path(tmp) / 'lab')
            # Fail compilation if these platform/protocol headers creep in.
            poison = Path(tmp) / 'poison'
            for header in ('Arduino.h', 'meshtastic/mesh.pb.h', 'LittleFS.h', 'lvgl.h'):
                path = poison / header
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text('#error Native lab must stay independent\n')
            subprocess.run([cxx, *flags, '-I', str(poison), '-I', str(ROOT / 'src'),
                            str(ROOT / 'tools/tests/fixtures/native_integration/two_nodes.cpp'),
                            '-o', binary], check=True)
            result = subprocess.run([binary], check=True, capture_output=True, text=True)
            self.assertIn('NO CRYPTO OR RADIO', result.stdout)


if __name__ == '__main__':
    unittest.main()
