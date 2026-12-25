"""W2 wallet ledger state-machine harness; in-memory fake is not flash validation."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class WalletLedger(unittest.TestCase):
    def test_native_ledger_core(self):
        compiler = shutil.which("g++")
        if not compiler:
            self.skipTest("g++ unavailable")
        with tempfile.TemporaryDirectory(prefix="hz-wallet-") as tmp:
            binary = str(Path(tmp) / "wallet")
            subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                            "-fno-exceptions", "-fno-rtti", "-I", str(ROOT / "src"),
                            str(ROOT / "tools/tests/fixtures/wallet/ledger.cpp"),
                            "-o", binary], check=True)
            subprocess.run([binary], check=True)


if __name__ == "__main__":
    unittest.main()
