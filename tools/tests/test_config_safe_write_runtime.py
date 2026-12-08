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
namespace HzDossierProfileRuntime {
bool loaded() { return false; }
uint8_t permissionMask(uint8_t) { return 0; }
const char *groupTag(uint8_t) { return nullptr; }
}
fs::FS PortduinoFS;
int main() {
    GermesConfig identity;
    std::strcpy(identity.charName, "Персонаж");
    std::strcpy(identity.callsign, "Alpha");
    identity.group = 1;
    identity.rank = 0;
    const std::string oldLong = identity.meshLongName();
    const std::string oldShort = identity.meshShortName();
    identity.rank = 3;
    std::strcpy(identity.charName, "Другое имя");
    assert(identity.meshLongName() == oldLong && identity.meshShortName() == oldShort);
    identity.group = 2;
    const std::string groupLong = identity.meshLongName();
    assert(groupLong != oldLong && identity.meshShortName() == oldShort);
    std::strcpy(identity.callsign, "Bravo");
    assert(identity.meshLongName() != groupLong && identity.meshShortName() != oldShort);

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

    def test_dossier_beacon_gate_first_send_retry_and_millis_wrap(self):
        with tempfile.TemporaryDirectory() as directory:
            tmp = Path(directory)
            (tmp / 'main.cpp').write_text(r'''
#include "germes/HzDossierBeaconGate.h"
#include <cassert>
#include <cstdint>
int main() {
    HzDossierBeaconGate gate;
    assert(!gate.pending());
    gate.request();
    assert(gate.pending() && gate.due(1200, 5000));
    gate.noteAttempt(1200, false);
    assert(gate.pending() && !gate.due(6199, 5000));
    assert(gate.due(6200, 5000));
    gate.noteAttempt(6200, true);
    assert(!gate.pending());
    gate.request();
    assert(gate.pending() && !gate.due(10000, 5000));
    assert(gate.due(11200, 5000));

    HzDossierBeaconGate wrapped;
    wrapped.request();
    wrapped.noteAttempt(UINT32_C(0xFFFFFF00), false);
    wrapped.request();
    assert(!wrapped.due(UINT32_C(0x00001287), 5000));
    assert(wrapped.due(UINT32_C(0x00001288), 5000));
}
''', encoding='utf-8')
            binary = tmp / 'beacon-gate'
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-I', str(ROOT / 'src'), str(tmp / 'main.cpp'),
                            '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_dossier_owner_change_is_confirmed_and_never_issues_second_reboot(self):
        ui = (ROOT / 'src/germes/GermesSetupUI.cpp').read_text(encoding='utf-8')
        start = ui.index('void GermesUI::saveDossier(void)')
        brace = ui.index('{', start)
        depth = 0
        end = None
        for index in range(brace, len(ui)):
            if ui[index] == '{':
                depth += 1
            elif ui[index] == '}':
                depth -= 1
                if depth == 0:
                    end = index + 1
                    break
        self.assertIsNotNone(end, 'saveDossier block is not balanced')
        save = ui[start:end]
        self.assertLess(save.index('oldMeshLongName'), save.index('strcpy(cfg.charName'))
        self.assertIn('oldMeshLongName != cfg.meshLongName()', save)
        self.assertIn('oldMeshShortName != cfg.meshShortName()', save)
        self.assertLess(save.index('view->announceDossier()'), save.index('askConfirm('))
        self.assertIn('if (!meshOwnerChanged)', save)
        self.assertIn('view->applyOwnerFromDossier()', save)
        self.assertNotIn('view->rebootNode()', save)

        view_h = (ROOT / 'src/germes/GermesView.h').read_text(encoding='utf-8')
        view_cpp = (ROOT / 'src/germes/GermesView.cpp').read_text(encoding='utf-8')
        self.assertIn('bool applyOwnerFromDossier(void);', view_h)
        self.assertIn('void flushDossierBeacon(uint32_t nowMs);', view_h)
        self.assertIn('if (dossierBeaconGate.pending())', view_cpp)
        self.assertIn('dossierBeaconGate.noteAttempt(nowMs, accepted);', view_cpp)
        announce_start = view_cpp.index('void GermesView::announceDossier(void)')
        announce = view_cpp[announce_start:view_cpp.index('\n}', announce_start) + 2]
        self.assertIn('dossierBeaconGate.request();', announce)
        self.assertIn('flushDossierBeacon(millis());', announce)


if __name__ == '__main__':
    unittest.main()
