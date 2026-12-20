"""Power-cycle the real battery tracker on the host filesystem double."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/build/tests"))
from test_persisted_files_runtime import FS_STUB

HARNESS = r'''
#include "PortduinoFS.h"
#include "horizon/HorizonBatteryStats.h"
#include <cassert>
fs::FS PortduinoFS;
const char *path="/horizon.battery", *tmp="/horizon.battery.tmp";

int main() {
    auto &fs=PortduinoFS;
    GmBatteryStats a;
    a.load();
    assert(!a.persistenceBlocked && !a.sessionActive);
    assert(a.observe(4110,92,true,-5,7000));
    assert(a.checkpointDue(7000,0,true) && a.save());
    a.observe(4030,91,true,-5,37500);
    assert(a.sessionSeconds==30 && a.checkpointDue(37500,7000,false));
    assert(a.save());
    a.observe(4040,91,true,-4,68000);
    assert(a.sessionSeconds==61 && !a.checkpointDue(68000,37500,false));
    assert(a.checkpointDue(157500,37500,false) && a.save());

    GmBatteryStats b;
    b.load();
    assert(!b.persistenceBlocked && b.sessionActive && b.sessionSeconds==61 && !b.sessions);
    assert(b.sessionStartPct==92 && b.sessionMinMv==4030 && b.sessionMaxMv==4110);
    b.observe(4045,91,false,0,100);
    b.observe(4010,90,true,-6,31000);
    assert(b.sessionSeconds==61 && b.dischargeStarts==1);
    b.observe(3990,89,true,-6,61000);
    assert(b.sessionSeconds==91 && b.dischargeSeconds==91);
    b.observe(-1,-1,false,0,91000);
    b.observe(3980,88,true,-6,121000);
    assert(b.sessionSeconds==91 && b.dischargeStarts==1);
    const auto original=*fs.files.at(path);
    fs.writeLimits[tmp]=10;
    assert(!b.save() && b.dirty && b.saveFailed && *fs.files.at(path)==original);
    fs.writeLimits.clear();
    fs.failReads.insert(tmp);
    assert(!b.save() && *fs.files.at(path)==original);
    fs.failReads.clear();
    fs.failRename.insert(tmp);
    assert(!b.save() && *fs.files.at(path)==original);
    fs.failRename.clear();
    assert(b.save() && !b.saveFailed);
    GmBatteryStats c;
    c.load();
    c.observe(3940,88,true,-6,UINT32_MAX-14999);
    c.observe(3930,87,true,-6,15000);
    assert(c.sessionSeconds==121 && c.dischargeStarts==1);
    c.observe(4190,93,true,7,45000);
    assert(!c.sessionActive && c.sessions==1 && c.lastSessionEndPct==87 &&
           c.lastSessionSeconds==121 && c.lastSessionMaxMv==4110 && !c.lastSessionIncomplete);
    c.observe(3980,91,true,-3,75000);
    assert(c.sessionActive && !c.sessionSeconds && c.dischargeStarts==2 && c.save());
    fs.failReads.insert(path);
    GmBatteryStats bad;
    bad.load();
    assert(bad.persistenceBlocked && bad.observe(4000,90,true,-4,1) && !bad.save());
    fs.failReads.clear();
    bad.load();
    assert(!bad.persistenceBlocked && bad.sessionActive && bad.lastSessionSeconds==121);
    for (auto line : {"GMBAT2 1 2", "GMBAT1 1 2 3 4 5 3500 4100 junk",
                      "GMBAT1 0 0 0 4294967296 0 0 0", "GMBAT1 0 0 0 0 0 4500 3000"}) {
        fs.seed(path,line);
        bad.load();
        assert(bad.persistenceBlocked);
        bad.observe(4000,90,true,-5,50);
        assert(!bad.save() && *fs.files.at(path)==line);
    }
    fs.seed(path,"GMBAT1 1 2 300 420 1500 3610 4240\r\n");
    bad.load();
    assert(!bad.persistenceBlocked && !bad.sessionActive && bad.dischargeSeconds==420);
    bad.observe(4100,92,true,-4,1);
    assert(bad.save());
    bad.load();
    assert(bad.sessionActive && bad.dischargeSeconds==420 && bad.dischargeStarts==3);
}
'''


class BatterySession(unittest.TestCase):
    def test_resume_and_checkpoint_faults(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            (base / 'PortduinoFS.h').write_text(FS_STUB, encoding='utf-8')
            (base / 'util').mkdir()
            (base / 'util/ILog.h').write_text('#define ILOG_INFO(...) ((void)0)\n')
            (base / 'main.cpp').write_text(HARNESS, encoding='utf-8')
            exe = base / 'battery'
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-DARCH_PORTDUINO', '-DHORIZON_PANEL_35', '-I', str(ROOT / 'src'),
                            '-I', tmp, str(ROOT / 'src/horizon/HorizonBatteryStats.cpp'),
                            str(base / 'main.cpp'), '-o', str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
