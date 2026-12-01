#!/usr/bin/env python3
"""Inspect a linked firmware, not compilation progress. No flashing or FS writes."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess

FORBIDDEN = (
    'ExternalNotificationModule::', 'PaxcounterModule::', 'PowerStressModule::',
    'RemoteHardwareModule::', 'EnvironmentTelemetryModule::',
    'AirQualityTelemetryModule::', 'HealthTelemetryModule::',
    'PowerTelemetryModule::', 'ReplyBotModule::', 'AudioModule::',
    'DetectionSensorModule::', 'RangeTestModule::',
)


def find_nm():
    for name in ('xtensa-esp32s3-elf-nm', 'xtensa-esp-elf-nm'):
        tool = shutil.which(name)
        if tool:
            return tool
    root = Path.home() / '.platformio/packages'
    matches = sorted(root.glob('**/bin/xtensa*-nm'))
    if not matches:
        raise RuntimeError('Xtensa nm not found; pass --nm explicitly')
    return str(matches[0])


def audit(elf, binary, nm):
    symbols = subprocess.run([nm, '-C', '--defined-only', str(elf)],
                             check=True, capture_output=True, text=True).stdout
    found = [name for name in FORBIDDEN if name + name[:-2] + '(' in symbols]
    return {'elf_bytes': elf.stat().st_size, 'app_bin_bytes': binary.stat().st_size,
            'excluded_module_constructors_found': found,
            'note': 'ELF includes debug info; app_bin_bytes is not RAM use. No hardware test.'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--nm')
    args = parser.parse_args()
    report = audit(args.build_dir / 'firmware.elf', args.build_dir / 'firmware.bin', args.nm or find_nm())
    text = json.dumps(report, ensure_ascii=False, indent=2) + '\n'
    (args.build_dir / 'germes-audit.json').write_text(text, encoding='utf-8')
    print(text, end='')
    return int(bool(report['excluded_module_constructors_found']))


if __name__ == '__main__':
    raise SystemExit(main())
