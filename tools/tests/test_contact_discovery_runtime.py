"""Run contact discovery using the actual view methods with two model radios."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
VIEW = (ROOT / 'src/horizon/HorizonView.cpp').read_text(encoding='utf-8')


def method(name):
    pos = VIEW.index('HorizonView::' + name + '(')
    return VIEW[VIEW.rfind('\n', 0, pos) + 1:VIEW.index('\n}', pos) + 2]


class ContactDiscovery(unittest.TestCase):
    def test_request_response_and_loss(self):
        src = (ROOT / 'tools/tests/fixtures/radio_boundary/contact_discovery.cpp').read_text(encoding='utf-8')
        methods = ('contactChannelReady', 'sendContactFrame', 'requestContactRefresh', 'handleContactDiscovery',
                   'contactDiscoveryTick', 'recordLiveContact')
        src = src.replace('// @METHODS@', '\n'.join(method(n) for n in methods))
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'discovery'
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-fno-exceptions',
                            '-I', str(ROOT/'src'), '-x', 'c++', '-', '-o', str(exe)], input=src, text=True, check=True)
            subprocess.run([str(exe)], check=True)

    def test_event_loop_and_network_lifetime(self):
        self.assertIn('handleContactDiscovery(payload)', method('onRadioPrivatePayload'))
        self.assertIn('contactDiscoveryTick(nowMs)', method('task_handler'))
        self.assertIn('contactDiscovery = {};', method('discardRadioCaches'))
        self.assertIn('contactDiscovery.covered()', method('flushDossierBeacon'))
        self.assertNotIn('requestContactRefresh()', method('setMyInfo'))


if __name__ == '__main__':
    unittest.main()
