"""W4 wallet interaction policy test; dependency-free C++ host test, not hardware acceptance."""
from pathlib import Path
import shutil, subprocess, tempfile, unittest
ROOT=Path(__file__).resolve().parents[2]
class WalletUX(unittest.TestCase):
 def test_native_walletux(self):
  compiler=shutil.which("g++")
  if not compiler:self.skipTest("g++ unavailable")
  with tempfile.TemporaryDirectory(prefix="hz-wallet-") as tmp:
   binary=str(Path(tmp)/"test")
   subprocess.run([compiler,"-std=c++17","-Wall","-Wextra","-Werror","-fno-exceptions","-fno-rtti","-I",str(ROOT/"src"),str(ROOT/"tools/tests/fixtures/wallet/ux_policy.cpp"),"-o",binary],check=True)
   subprocess.run([binary],check=True)
if __name__=="__main__":unittest.main()
