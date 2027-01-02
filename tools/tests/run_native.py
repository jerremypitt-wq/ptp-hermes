#!/usr/bin/env python3
"""Fast dependency-free Native critical-path checks, NOT a firmware/RF test."""
from pathlib import Path
import argparse
import os
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
SUITES = (
    ("test_gnss_runtime.py", "HORIZON_GNSS_SANITIZE"),
    ('test_native_app_runtime.py', 'HORIZON_APP_SANITIZE'),
    ('test_native_integration_runtime.py', 'HORIZON_INTEGRATION_SANITIZE'),
    ('test_sequence_lease_runtime.py', 'HORIZON_SEQUENCE_SANITIZE'),
    ('test_replay_window_runtime.py', 'HORIZON_REPLAY_SANITIZE'),
    ('test_native_relay_runtime.py', 'HORIZON_RELAY_SANITIZE'),
    ('test_native_airtime_runtime.py', 'HORIZON_AIRTIME_SANITIZE'),
    ('test_wallet_ledger_runtime.py', 'HORIZON_WALLET_SANITIZE'),
    ('test_wallet_journal_runtime.py', 'HORIZON_WALLET_JOURNAL_SANITIZE'),
    ('test_wallet_wire_runtime.py', 'HORIZON_WALLET_WIRE_SANITIZE'),
    ('test_wallet_ux_runtime.py', 'HORIZON_WALLET_UX_SANITIZE'),
    ('test_wallet_grant_runtime.py', 'HORIZON_WALLET_GRANT_SANITIZE'),
    ('test_wallet_protocol_runtime.py', 'HORIZON_WALLET_PROTOCOL_SANITIZE'),
    ('test_wallet_menu_runtime.py', 'HORIZON_WALLET_MENU_SANITIZE'),
    ('test_wallet_fs_fail_closed.py', 'HORIZON_WALLET_FS_SANITIZE'),
    ('test_horizon_naming.py', 'HORIZON_NAMING_SANITIZE'),
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sanitize', action='store_true', help='require host ASan/UBSan toolchain support')
    args = parser.parse_args()
    if not shutil.which('g++'):
        parser.error('g++ required; refusing an all-skipped success')
    env = os.environ.copy()
    if args.sanitize:
        env['ASAN_OPTIONS'] = 'detect_leaks=1:halt_on_error=1'
        env['UBSAN_OPTIONS'] = 'halt_on_error=1'
        for _, flag in SUITES:
            env[flag] = '1'
    for suite, _ in SUITES:
        print(f'Native host check: {suite}', flush=True)
        result = subprocess.run([sys.executable, str(ROOT / 'tools/tests' / suite)], cwd=ROOT, env=env)
        if result.returncode:
            return result.returncode
    print('Native host critical path PASS; fake medium/verifier/storage, NO RF/CRYPTO/HARDWARE validation.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
