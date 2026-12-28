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
#include "horizon/HorizonConfig.h"
#include "horizon/HorizonActivity.h"
#include "horizon/HorizonProfileRuntime.h"
#include <cassert>
#include <cstring>
fs::FS PortduinoFS;
int main() {
    const uint8_t bundle[] = {PROFILE_VECTOR};
    const uint32_t crc = HorizonProfileRuntime::checksum(bundle, sizeof(bundle));
    auto &profileConfig = HorizonConfig::instance();
    assert(HorizonProfileRuntime::stage(0, bundle, sizeof(bundle), crc));
    assert(HorizonProfileRuntime::active() == nullptr);
    profileConfig.profileSlot = 0;
    profileConfig.profileCrc = crc;
    const auto *installed = HorizonProfileRuntime::active();
    assert(installed && installed->groupCount == HorizonStrings::kGroupCount);
    for (uint8_t index = 0; index < HorizonStrings::kGroupCount; ++index) {
        const auto *group = HorizonProfileRuntime::groupByIndex(index);
        assert(group);
        assert(!strcmp(group->label, HorizonStrings::kHorizonGroups[index]));
        assert(!strcmp(group->tag, HorizonStrings::kHorizonGroupTags[index]));
    }
    PortduinoFS.writeLimits["/horizon.profile.b"] = 4;
    assert(!HorizonProfileRuntime::stage(1, bundle, sizeof(bundle), crc));
    assert(!HorizonProfileRuntime::stage(1, bundle, sizeof(bundle), crc ^ 1));
    assert(HorizonProfileRuntime::active() != nullptr);
    assert(profileConfig.profileSlot == 0);
    PortduinoFS.writeLimits.clear();
    const uint8_t expanded[] = {EXPANDED_VECTOR};
    const auto expandedCrc = HorizonProfileRuntime::checksum(expanded, sizeof(expanded));
    profileConfig.characterGroupId = HorizonProfileRuntime::characterGroupKey();
    profileConfig.characterRankId = "rank.warden";
    assert(HorizonProfileRuntime::stage(1, expanded, sizeof(expanded), expandedCrc));
    profileConfig.profileSlot = 1;
    profileConfig.profileCrc = expandedCrc;
    assert(HorizonProfileRuntime::characterGroupKey() == "group.horizon.0");
    assert(HorizonProfileRuntime::characterRankKey() == "rank.warden");
    assert(!strcmp(HorizonProfileRuntime::characterRankLabel(), "Хранитель"));
    assert(!profileConfig.hasRankPermission(HorizonProfileRuntime::characterPermissionRank(),
                                            HorizonConfig::kPermAnnouncements));
    const auto options = HorizonProfileRuntime::characterGroupOptions();
    assert(options.back().id == "group.horizon.0");
    assert(!strcmp(options.back().label, "Подразделение другого профиля"));
    profileConfig.characterGroupId = "group.forest";
    profileConfig.rank = 10;
    assert(!strcmp(HorizonProfileRuntime::characterGroupLabel(), "Лесные"));
    assert(!strcmp(HorizonProfileRuntime::characterGroupTag(), "ЛЕС"));
    assert(profileConfig.save());
    profileConfig.load();
    assert(profileConfig.characterGroupId == "group.forest" && profileConfig.characterRankId == "rank.warden");
    assert(profileConfig.rank == 0);
    assert(HorizonProfileRuntime::characterRankKey() == "rank.warden");
    PortduinoFS = fs::FS{};
    HorizonConfig factory;
    factory.load();
    assert(!factory.legacyHermesGroups);
    assert(!strcmp(factory.builtinGroupLabel(2), "Свобода"));
    assert(factory.meshLongName().find("[ОДН]") != std::string::npos);
    assert(factory.save());
    HorizonConfig factoryReloaded;
    factoryReloaded.load();
    assert(!factoryReloaded.legacyHermesGroups);
    PortduinoFS.seed("/horizon.cfg", "group=2\nbrand=0\n");
    HorizonConfig existing;
    existing.load();
    assert(existing.group == 2 && existing.legacyHermesGroups);
    assert(!strcmp(existing.builtinGroupLabel(2), "2-я рота"));
    assert(existing.meshLongName().find("[2Р]") != std::string::npos);
    assert(existing.save());
    existing.load();
    assert(existing.group == 2 && existing.legacyHermesGroups);
    PortduinoFS = fs::FS{};
    HorizonConfig identity;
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

    HorizonConfig fresh;
    assert(fresh.theme == HorizonStrings::kDefaultTheme && fresh.theme == 4);
    fresh.resetToDefaults(); assert(fresh.theme == 4);
    for(int saved=0; saved<=5; ++saved) {
        PortduinoFS=fs::FS{};
        PortduinoFS.seed("/horizon.cfg", "theme=" + std::to_string(saved) + "\n");
        HorizonConfig loaded;loaded.load();
        assert(loaded.theme == (saved == 5 ? 3 : saved));
    }
    for(int appearance=0;appearance<10;++appearance) {
        PortduinoFS=fs::FS{};
        HorizonConfig saved;saved.resetToDefaults();
        saved.theme=appearance;
        assert(saved.save());
        HorizonConfig loaded;loaded.load();assert(loaded.theme==appearance);
    }
    PortduinoFS=fs::FS{};
    HorizonConfig initial; initial.resetToDefaults(); initial.setPin("1234");
    initial.setUserPin("5678"); initial.lockEnabled=true;
    assert(initial.save());
    const std::string original=*PortduinoFS.files.at("/horizon.cfg");
    assert(!initial.checkPin("5678") && initial.checkUnlockPin("1234"));
    // The live file and both PINs survive any failed reset, including
    // reboot between cleanup stages or a failure of the final rename.
    for(int fault=0;fault<=5;++fault) {
        PortduinoFS=fs::FS{};
        PortduinoFS.seed("/horizon.cfg",original);
        HorizonConfig current;current.load();
        const char *tmp="/horizon.reset.tmp";
        if(fault==0) PortduinoFS.failWriteOpen.insert(tmp);
        if(fault==1) PortduinoFS.writeLimits[tmp]=13;
        if(fault==2) PortduinoFS.failReads.insert(tmp);
        if(fault==4) PortduinoFS.failRename.insert(tmp);
        int calls=0;
        using Reset=HorizonConfig::ResetResult;
        const auto result=current.resetAfterCleanup([&](){
            ++calls;
            HorizonConfig interrupted;interrupted.load();
            assert(!interrupted.loadFailed() && interrupted.checkPin("1234"));
            assert(interrupted.checkUnlockPin("5678") && interrupted.lockEnabled);
            assert(*PortduinoFS.files.at("/horizon.cfg")==original);
            return fault!=3;
        });
        assert(calls==(fault>=3));
        assert(result==(fault<3?Reset::PrepareFailed:fault==3?Reset::CleanupFailed:
                        fault==4?Reset::CommitFailed:Reset::Ok));
        HorizonConfig reboot;reboot.load();
        for(const auto *config:{&reboot,&current}) {
            assert(!config->loadFailed());
            assert(config->checkPin("1234")== (fault!=5));
            assert(config->checkUnlockPin("5678")== (fault!=5));
            assert(config->lockEnabled==(fault!=5));
        }
        if(fault<5) assert(*PortduinoFS.files.at("/horizon.cfg")==original);
        PortduinoFS.failWriteOpen.clear();PortduinoFS.writeLimits.clear();
        PortduinoFS.failReads.clear();PortduinoFS.failRename.clear();
        assert(reboot.resetAfterCleanup([](){return true;})==Reset::Ok);
        assert(!reboot.lockEnabled && !reboot.userPin[0]);
    }
    for(bool remove:{false,true}) {
        for(bool fault:{false,true}) {
            PortduinoFS=fs::FS{};PortduinoFS.seed("/horizon.cfg",original);
            HorizonConfig change;change.load();
            if(remove){change.userPin[0]=0;change.lockEnabled=false;}
            else change.setUserPin("0042");
            if(fault) PortduinoFS.failRename.insert("/horizon.cfg.tmp");
            assert(change.save()==!fault);
            HorizonConfig reboot;reboot.load();
            assert(!reboot.loadFailed() && reboot.checkPin("1234") && !reboot.checkPin("0042"));
            assert(reboot.checkUnlockPin("5678")==fault && reboot.lockEnabled==(fault || !remove));
            assert(reboot.checkUnlockPin("0042")==(!fault && !remove));
        }
    }
    PortduinoFS=fs::FS{};PortduinoFS.seed("/horizon.cfg",original);
    initial.brightness=99; assert(initial.save());
    const size_t wanted=PortduinoFS.files.at("/horizon.cfg")->size();
    for(size_t n=0;n<original.size();++n) {
        PortduinoFS.seed("/horizon.cfg",original.substr(0,n));
        HorizonConfig damaged; damaged.load();
        assert(damaged.loadFailed() && damaged.lockEnabled);
        assert(!damaged.checkUnlockPin("0000") && !damaged.save());
        assert(*PortduinoFS.files.at("/horizon.cfg")==original.substr(0,n));
    }
    auto damagedBytes=original;
    damagedBytes[original.find("5678")]='9';
    PortduinoFS.seed("/horizon.cfg",damagedBytes);
    HorizonConfig corrupted; corrupted.load(); assert(corrupted.loadFailed());
    PortduinoFS.seed("/horizon.cfg",original);
    PortduinoFS.failReads.insert("/horizon.cfg");
    corrupted.load(); assert(corrupted.loadFailed() && !corrupted.save());
    PortduinoFS.failReads.clear();
    corrupted.load(); assert(!corrupted.loadFailed() && corrupted.checkUnlockPin("5678"));
    for(size_t limit=0;limit<wanted;++limit) {
        PortduinoFS=fs::FS{}; PortduinoFS.seed("/horizon.cfg",original);
        HorizonConfig cfg; cfg.load(); cfg.brightness=99;
        PortduinoFS.writeLimits["/horizon.cfg.tmp"]=limit;
        assert(!cfg.save() && cfg.saveFailed());
        assert(*PortduinoFS.files.at("/horizon.cfg")==original);
        HorizonConfig reboot; reboot.load();
        assert(reboot.lockEnabled && reboot.checkPin("1234") && reboot.checkUnlockPin("5678"));
    }
    for(int fault=0;fault<3;++fault) {
        PortduinoFS=fs::FS{}; PortduinoFS.seed("/horizon.cfg",original);
        HorizonConfig cfg;cfg.load();cfg.brightness=99;
        if(fault==0) PortduinoFS.failWriteOpen.insert("/horizon.cfg.tmp");
        if(fault==1) PortduinoFS.failReads.insert("/horizon.cfg.tmp");
        if(fault==2) PortduinoFS.failRename.insert("/horizon.cfg.tmp");
        assert(!cfg.save() && cfg.saveFailed());
        assert(*PortduinoFS.files.at("/horizon.cfg")==original);
        PortduinoFS.failWriteOpen.clear();PortduinoFS.failReads.clear();PortduinoFS.failRename.clear();
        assert(cfg.save() && cfg.saveFailed()); // sticky warning
        HorizonConfig reboot;reboot.load();assert(reboot.brightness==99 && reboot.checkPin("1234"));
    }
    PortduinoFS=fs::FS{};HorizonConfig cfg;cfg.resetToDefaults();assert(cfg.save());
    cfg.profileSlot = 1;
    cfg.profileCrc = 0xff00ff00u;
    cfg.walletProfilePending = true;
    cfg.walletProfileOwner = 0xfff00000u;
    cfg.walletProfileBalance = INT64_MAX;
    strcpy(cfg.walletProfileOperation, "0123456789abcdef0123456789abcdef");
    assert(cfg.save());
    HorizonConfig interrupted; interrupted.load();
    assert(interrupted.profileSlot == 1 && interrupted.profileCrc == 0xff00ff00u);
    assert(interrupted.walletProfilePending && interrupted.walletProfileOwner == cfg.walletProfileOwner);
    assert(interrupted.walletProfileBalance == cfg.walletProfileBalance);
    assert(!strcmp(interrupted.walletProfileOperation, cfg.walletProfileOperation));
    interrupted.walletProfilePending = false;
    assert(interrupted.save());
    interrupted.load();
    assert(!interrupted.walletProfilePending);
    auto before=*PortduinoFS.files.at("/horizon.cfg");
    strcpy(cfg.callsign,"name\nlockEnabled=0");assert(!cfg.save());
    assert(*PortduinoFS.files.at("/horizon.cfg")==before);
    const auto clockWrites=horizonActivity().clockWrites;
    assert(cfg.saveTime(1700000000,123));before=*PortduinoFS.files.at("/horizon.time");
    PortduinoFS.writeLimits["/horizon.time.tmp"]=3;
    assert(!cfg.saveTime(1800000000,321));assert(*PortduinoFS.files.at("/horizon.time")==before);
    assert(horizonActivity().clockWrites==clockWrites+1);
    cfg.loadTime();assert(cfg.savedEpoch==1700000000 && cfg.savedMs==123);
}
'''

class ConfigSafeWrite(unittest.TestCase):
    def test_actual_config_and_time_writers(self):
        with tempfile.TemporaryDirectory() as directory:
            tmp = Path(directory)
            file_methods = """
    void flush() {}
    size_t write(const uint8_t *bytes, size_t n) {
        if (!data) return 0;
        const size_t count = n < writeLimit ? n : writeLimit;
        data->append(reinterpret_cast<const char *>(bytes), count);
        writeLimit -= count;
        return count;
    }
"""
            (tmp / 'PortduinoFS.h').write_text(FS_STUB.replace('    void close() {}', file_methods + '    void close() {}'))
            sys.path.insert(0, str(ROOT / 'tools'))
            from service_center.horizon_profiles import builtin_profiles
            from service_center.profile_bundle import encode_dossier_bundle
            horizon = next(profile for profile in builtin_profiles()
                           if profile["profileId"] == "builtin.horizon")
            bundle = encode_dossier_bundle(horizon)
            dossier = horizon["dossier"]
            dossier["rankOptions"].append({"id": "rank.warden", "legacyIndex": 10, "label": "Хранитель"})
            dossier["groupOptions"][0] = {"id": "group.forest", "legacyIndex": 0, "label": "Лесные", "tag": "ЛЕС"}
            dossier["defaults"]["groupId"] = "group.forest"
            expanded = encode_dossier_bundle(horizon)
            (tmp / 'util').mkdir()
            (tmp / 'util/ILog.h').write_text('#define ILOG_INFO(...) ((void)0)\n#define ILOG_ERROR(...) ((void)0)\n')
            source = HARNESS.replace('PROFILE_VECTOR', ','.join(map(str, bundle)))
            (tmp / 'main.cpp').write_text(source.replace('EXPANDED_VECTOR', ','.join(map(str, expanded))))
            binary = tmp / 'config'
            flags = ['-std=c++17', '-DARCH_PORTDUINO', '-Wall', '-Wextra', '-Werror']
            if os.getenv('HORIZON_CHAT_SANITIZE') == '1':
                flags += ['-O1', '-g', '-fno-pie', '-no-pie', '-fsanitize=address,undefined']
            subprocess.run(['g++', *flags, '-I', str(tmp), '-I', str(ROOT / 'src'),
                            str(ROOT / 'src/horizon/HorizonConfig.cpp'),
                            str(ROOT / 'src/horizon/HorizonProfileRuntime.cpp'),
                            str(ROOT / 'src/horizon/HorizonStrings.cpp'), str(tmp / 'main.cpp'),
                            '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_dossier_beacon_gate_first_send_retry_and_millis_wrap(self):
        with tempfile.TemporaryDirectory() as directory:
            tmp = Path(directory)
            (tmp / 'main.cpp').write_text(r'''
#include "horizon/HzDossierBeaconGate.h"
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

    def test_dossier_owner_change_is_saved_before_queueing(self):
        ui = (ROOT / 'src/horizon/HorizonSetupUI.cpp').read_text(encoding='utf-8')
        start = ui.index('void HorizonUI::saveDossier(void)')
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
        self.assertIn('oldMeshLongName != cfg.meshLongName(HorizonProfileRuntime::characterGroupTag())', save)
        self.assertIn('oldMeshShortName != cfg.meshShortName()', save)
        self.assertIn('cfg.meshOwnerManaged |= meshOwnerChanged;', save)
        self.assertLess(save.index('if (!cfg.save())'), save.index('view->syncDossierOwner()'))
        self.assertIn('if (meshOwnerChanged)', save)
        self.assertNotIn('askConfirm(', save)
        self.assertNotIn('view->rebootNode()', save)

        view_h = (ROOT / 'src/horizon/HorizonView.h').read_text(encoding='utf-8')
        view_cpp = (ROOT / 'src/horizon/HorizonView.cpp').read_text(encoding='utf-8')
        self.assertIn('bool applyOwnerFromDossier(void);', view_h)
        self.assertIn('void flushDossierBeacon(uint32_t nowMs);', view_h)
        self.assertIn('if (dossierBeaconGate.pending())', view_cpp)
        self.assertIn('dossierBeaconGate.noteAttempt(nowMs, accepted);', view_cpp)
        announce_start = view_cpp.index('void HorizonView::announceDossier(bool includeWallet)')
        announce = view_cpp[announce_start:view_cpp.index('\n}', announce_start) + 2]
        self.assertIn('dossierBeaconGate.request();', announce)
        self.assertIn('flushDossierBeacon(millis());', announce)


if __name__ == '__main__':
    unittest.main()
