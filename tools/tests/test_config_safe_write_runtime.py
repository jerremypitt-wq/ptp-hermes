"""Actual config/time writers with filesystem faults; no flash/power-loss proof."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/build/tests'))
from test_persisted_files_runtime import FS_STUB

HARNESS = r'''
#include "PortduinoFS.h"
#include "germes/GermesConfig.h"
#include <cassert>
#include <cstring>
fs::FS PortduinoFS;
int main() {
    GermesConfig fresh;
    assert(fresh.theme == GermesStrings::kDefaultTheme && fresh.theme == 4);
    fresh.resetToDefaults(); assert(fresh.theme == 4);
    for(int saved=0; saved<=5; ++saved) {
        PortduinoFS=fs::FS{};
        PortduinoFS.seed("/germes.cfg", "theme=" + std::to_string(saved) + "\n");
        GermesConfig loaded;loaded.load();
        assert(loaded.theme == (saved == 5 ? 3 : saved));
    }
    for(int appearance=0;appearance<10;++appearance) {
        PortduinoFS=fs::FS{};
        GermesConfig saved;saved.resetToDefaults();
        saved.theme=appearance;saved.themeColors[0]=1;saved.themeColors[1]=2;
        saved.themeColors[appearance<5 ? 1 : 0]=appearance%5;
        assert(saved.save());
        GermesConfig loaded;loaded.load();assert(loaded.theme==appearance);
        assert(loaded.themeColors[0]==saved.themeColors[0]);
        assert(loaded.themeColors[1]==saved.themeColors[1]);
    }
    PortduinoFS=fs::FS{};
    GermesConfig initial; initial.resetToDefaults(); initial.setPin("1234");
    initial.setUserPin("5678"); initial.lockEnabled=true;
    assert(initial.save());
    const std::string original=*PortduinoFS.files.at("/germes.cfg");
    initial.brightness=99; assert(initial.save());
    const size_t wanted=PortduinoFS.files.at("/germes.cfg")->size();
    for(size_t limit=0;limit<wanted;++limit) {
        PortduinoFS=fs::FS{}; PortduinoFS.seed("/germes.cfg",original);
        GermesConfig cfg; cfg.load(); cfg.brightness=99;
        PortduinoFS.writeLimits["/germes.cfg.tmp"]=limit;
        assert(!cfg.save() && cfg.saveFailed());
        assert(*PortduinoFS.files.at("/germes.cfg")==original);
        GermesConfig reboot; reboot.load();
        assert(reboot.lockEnabled && reboot.checkPin("1234") && reboot.checkUnlockPin("5678"));
    }
    for(int fault=0;fault<3;++fault) {
        PortduinoFS=fs::FS{}; PortduinoFS.seed("/germes.cfg",original);
        GermesConfig cfg;cfg.load();cfg.brightness=99;
        if(fault==0) PortduinoFS.failWriteOpen.insert("/germes.cfg.tmp");
        if(fault==1) PortduinoFS.failReads.insert("/germes.cfg.tmp");
        if(fault==2) PortduinoFS.failRename.insert("/germes.cfg.tmp");
        assert(!cfg.save() && cfg.saveFailed());
        assert(*PortduinoFS.files.at("/germes.cfg")==original);
        PortduinoFS.failWriteOpen.clear();PortduinoFS.failReads.clear();PortduinoFS.failRename.clear();
        assert(cfg.save() && cfg.saveFailed()); // sticky warning
        GermesConfig reboot;reboot.load();assert(reboot.brightness==99 && reboot.checkPin("1234"));
    }
    PortduinoFS=fs::FS{};GermesConfig cfg;cfg.resetToDefaults();assert(cfg.save());
    auto before=*PortduinoFS.files.at("/germes.cfg");
    strcpy(cfg.callsign,"name\nlockEnabled=0");assert(!cfg.save());
    assert(*PortduinoFS.files.at("/germes.cfg")==before);
    assert(cfg.saveTime(1700000000,123));before=*PortduinoFS.files.at("/germes.time");
    PortduinoFS.writeLimits["/germes.time.tmp"]=3;
    assert(!cfg.saveTime(1800000000,321));assert(*PortduinoFS.files.at("/germes.time")==before);
    cfg.loadTime();assert(cfg.savedEpoch==1700000000 && cfg.savedMs==123);
}
'''

class ConfigSafeWrite(unittest.TestCase):
    def test_actual_config_and_time_writers(self):
        with tempfile.TemporaryDirectory() as directory:
            tmp = Path(directory)
            (tmp / 'PortduinoFS.h').write_text(FS_STUB)
            (tmp / 'util').mkdir()
            (tmp / 'util/ILog.h').write_text('#define ILOG_INFO(...) ((void)0)\n#define ILOG_ERROR(...) ((void)0)\n')
            (tmp / 'main.cpp').write_text(HARNESS)
            binary = tmp / 'config'
            flags = ['-std=c++17', '-DARCH_PORTDUINO', '-Wall', '-Wextra', '-Werror']
            if os.getenv('GERMES_CHAT_SANITIZE') == '1':
                flags += ['-O1', '-g', '-fno-pie', '-no-pie', '-fsanitize=address,undefined']
            subprocess.run(['g++', *flags, '-I', str(tmp), '-I', str(ROOT / 'src'),
                            str(ROOT / 'src/germes/GermesConfig.cpp'),
                            str(ROOT / 'src/germes/GermesStrings.cpp'), str(tmp / 'main.cpp'),
                            '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

if __name__ == '__main__':
    unittest.main()
