"""Composition contract and linked-ELF audit; no hardware assertions."""
from pathlib import Path
import configparser
import importlib.util
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('firmware_audit', ROOT/'tools/build/audit_firmware.py')
audit = importlib.util.module_from_spec(spec)
spec.loader.exec_module(audit)


class FirmwareProfile(unittest.TestCase):
    def test_profile_keeps_protocol_and_storage(self):
        cfg = configparser.ConfigParser(interpolation=None)
        cfg.read(ROOT/'fw/horizon_envs.ini')
        flags = cfg['horizon_functional_profile']['build_flags']
        for feature in ('ENVIRONMENTAL_SENSOR', 'AIR_QUALITY_SENSOR', 'HEALTH_TELEMETRY',
                        'POWER_TELEMETRY', 'PAXCOUNTER', 'AUDIO', 'REMOTEHARDWARE',
                        'POWERSTRESS', 'REPLYBOT', 'DETECTIONSENSOR', 'RANGETEST', 'EXTERNALNOTIFICATION'):
            self.assertIn('MESHTASTIC_EXCLUDE_'+feature+'=1', flags)
        for feature in ('MODULES', 'PKI', 'ADMIN', 'GPS', 'TEXTMESSAGE', 'WAYPOINT',
                        'NODEINFO', 'TRAFFIC_MANAGEMENT', 'STOREFORWARD'):
            self.assertNotIn('MESHTASTIC_EXCLUDE_'+feature+'=', flags)
        for panel in ('35','50','70'):
            effective = cfg['env:elecrow-adv-'+panel+'-horizon']['build_flags']
            self.assertIn('${horizon_functional_profile.build_flags}', effective)
            self.assertEqual('MESHTASTIC_EXCLUDE_I2C=1' in effective, panel != '35')
            if panel == '35':
                for sensor in ('ACCELEROMETER', 'MAGNETOMETER'):
                    self.assertIn('MESHTASTIC_EXCLUDE_'+sensor+'=1', effective)
        view = (ROOT/'src/horizon/HorizonView.cpp').read_text()
        self.assertIn('store.loadMessages()', view)
        self.assertIn('HorizonSound::instance().init()', view)
        # No synchronous offloading/RTOS rewrites mixed into composition changes.
        glue = (ROOT/'fw/tftSetup_horizon.cpp').read_text()
        self.assertIn('PacketAPI::create', glue)
        self.assertIn('xTaskCreatePinnedToCore', glue)

    def test_versioned_images_and_stale_pairs(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d)
            for suffix in ('.elf','.bin'):
                (root/('firmware-elecrow-2.9.0'+suffix)).write_bytes(b'test')
            elf,binary=audit.resolve_images(root)
            self.assertEqual(elf.stem,binary.stem)
            (root/'firmware-old.elf').write_bytes(b'stale elf only')
            self.assertEqual(audit.resolve_images(root)[0],elf)
            (root/'firmware-old.bin').write_bytes(b'ambiguous pair')
            with self.assertRaises(RuntimeError): audit.resolve_images(root)

    def test_audit_uses_linked_symbols_not_cpp_filenames(self):
        if not shutil.which('g++') or not shutil.which('nm'):
            self.skipTest('native compiler/binutils unavailable')
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            binary = root/'firmware.bin'
            binary.write_bytes(b'app')
            cpp = root/'test.cpp'
            for excluded in (False, True):
                cpp.write_text('class ExternalNotificationModule {public: ExternalNotificationModule();};\n'
                               'ExternalNotificationModule::ExternalNotificationModule() {}\n'
                               if excluded else 'int allowedHelper(){return 1;}\n')
                elf = root/'firmware.elf'
                subprocess.run(['g++','-c',str(cpp),'-o',str(elf)],check=True)
                report = audit.audit(elf,binary,'nm')
                self.assertEqual(bool(report['excluded_module_constructors_found']),excluded)
                self.assertEqual(report['app_bin_bytes'],3)


if __name__ == '__main__':
    unittest.main()
