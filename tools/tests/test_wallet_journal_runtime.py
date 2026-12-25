"""Wallet snapshot/journal host test. MemSlots is a fake, not LittleFS durability."""
from pathlib import Path
import shutil, subprocess, tempfile, unittest
ROOT=Path(__file__).resolve().parents[2]
class WalletJournal(unittest.TestCase):
 def test_snapshot_and_two_slot_policy(self):
  cxx=shutil.which("g++")
  if not cxx:self.skipTest("g++ unavailable")
  with tempfile.TemporaryDirectory(prefix="hz-wallet-journal-") as tmp:
   exe=str(Path(tmp)/"wallet-journal")
   subprocess.run([cxx,"-std=c++17","-Wall","-Wextra","-Werror","-fno-exceptions","-fno-rtti",
    "-I",str(ROOT/"src"),str(ROOT/"tools/tests/fixtures/wallet/journal.cpp"),"-o",exe],check=True)
   subprocess.run([exe],check=True)
if __name__=="__main__":unittest.main()
