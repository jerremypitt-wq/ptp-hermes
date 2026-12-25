"""Wallet W3 protocol/boot composition native test."""
from pathlib import Path
import shutil,subprocess,tempfile,unittest
ROOT=Path(__file__).resolve().parents[2]
class WalletProtocol(unittest.TestCase):
 def test_protocol(self):
  compiler=shutil.which("g++")
  if not compiler:self.skipTest("g++ unavailable")
  with tempfile.TemporaryDirectory(prefix="hz-wallet-proto-") as tmp:
   exe=str(Path(tmp)/"test")
   subprocess.run([compiler,"-std=c++17","-Wall","-Wextra","-Werror","-fno-exceptions","-fno-rtti","-I",str(ROOT/"src"),str(ROOT/"tools/tests/fixtures/wallet/protocol.cpp"),"-o",exe],check=True)
   subprocess.run([exe],check=True)
if __name__=="__main__":unittest.main()
