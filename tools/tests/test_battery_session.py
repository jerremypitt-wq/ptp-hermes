"""Exercise the battery tracker, gauge and view with simulated storage and inputs."""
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
    assert(a.observe(4110,92*256,true,-5,7000,false));
    assert(a.checkpointDue(7000,0,true) && a.save());
    a.observe(4030,91*256+4,true,-5,37500,false);
    assert(a.sessionSeconds==30 && a.checkpointDue(37500,7000,false));
    assert(a.save());
    a.observe(4040,91*256,true,-4,68000,false);
    assert(a.sessionSeconds==61 && !a.checkpointDue(68000,37500,false));
    assert(a.checkpointDue(157500,37500,false) && a.save());

    GmBatteryStats b;
    b.load();
    assert(!b.persistenceBlocked && b.sessionActive && b.sessionSeconds==61 && !b.sessions);
    assert(b.sessionStartPct==92 && b.sessionMinMv==4030 && b.sessionMaxMv==4110);
    b.observe(4045,91*256,false,0,100,false);
    b.observe(4010,90*256,true,-6,31000,false);
    assert(b.sessionSeconds==61 && b.dischargeStarts==1);
    b.observe(3990,89*256,true,-6,61000,false);
    assert(b.sessionSeconds==91 && b.dischargeSeconds==91);
    b.observe(-1,-1,false,0,91000,false);
    b.observe(3980,88*256,true,-6,121000,false);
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
    assert(b.diagnostics().failures==3 && b.diagnostics().saves==1);
    assert(b.diagnostics().invalid==1 && b.diagnostics().noRate==1);
    GmBatteryStats c;
    c.load();
    c.observe(3940,88*256,true,-6,UINT32_MAX-14999,false);
    c.observe(3930,87*256,true,-6,15000,false);
    assert(c.sessionSeconds==121 && c.dischargeStarts==1);
    c.observe(4190,93*256,true,7,45000,false);
    assert(!c.sessionActive && c.sessions==1 && c.lastSessionEndPct==87 &&
           c.lastSessionSeconds==121 && c.lastSessionMaxMv==4110 && !c.lastSessionIncomplete);
    c.observe(3980,91*256,true,-3,75000,false);
    assert(c.sessionActive && !c.sessionSeconds && c.dischargeStarts==2 && c.save());
    // The gauge still indicates discharge when a charger is attached.
    using State = GmBatteryStats::State;
    c.observe(4000,91*256,true,-3,105000,false);
    c.observe(4050,91*256+1,true,-3,135000,false);
    assert(!c.sessionSeconds && c.state()==State::Paused);
    assert(c.remainingMinutes(91,true,-3)==-1);
    c.observe(4040,91*256,true,-3,165000,true);
    assert(!c.sessionSeconds && c.state()==State::UsbHost);
    c.observe(4020,90*256,true,-3,195000,false);
    assert(!c.sessionSeconds); // no interval spans the USB disconnect
    c.observe(4010,90*256-1,true,-3,225500,false);
    assert(c.sessionSeconds==30 && c.dischargeSeconds==151 && c.state()==State::Discharging);
    assert(c.remainingMinutes(90,true,-3)>0 && c.save());

    const auto beforeReset=*fs.files.at(path);
    fs.writeLimits[tmp]=10;
    assert(!c.resetRuntime() && c.sessionSeconds==30 && *fs.files.at(path)==beforeReset);
    fs.writeLimits.clear();
    fs.failReads.insert(tmp);
    assert(!c.resetRuntime() && c.sessionSeconds==30 && *fs.files.at(path)==beforeReset);
    fs.failReads.clear();
    fs.failRename.insert(tmp);
    assert(!c.resetRuntime() && c.sessionSeconds==30 && *fs.files.at(path)==beforeReset);
    fs.failRename.clear();
    assert(c.diagnostics().failures==3);
    assert(c.resetRuntime() && c.state()==State::Paused && !c.sessionSeconds);
    assert(c.sessionStartPct==90 && c.sessionStartMv==4010 && c.sessionMinMv==4010);
    c.observe(3990,89*256,true,-3,256000,false);
    assert(!c.sessionSeconds && c.dischargeStarts==2);
    c.observe(3970,88*256,true,-3,286500,false);
    assert(c.sessionSeconds==30 && c.checkpointDue(286500,256000,false));
    GmBatteryStats restored;
    restored.load(); // persisted reset, no intervening checkpoint
    assert(restored.sessionActive && !restored.sessionSeconds && restored.dischargeSeconds==151);
    assert(restored.dischargeStarts==2 && restored.sessions==1 && restored.lastSessionSeconds==121);
    restored.observe(4060,92*256,true,4,1000,true);
    restored.observe(4100,93*256,true,4,31000,true);
    assert(restored.state()==State::Charging && !restored.sessionActive);
    assert(restored.sessions==1 && restored.lastSessionSeconds==121);
    assert(restored.chargeSeconds==30 && restored.charged256==256);
    assert(restored.resetRuntime() && restored.chargeSeconds==30 && restored.charged256==256);
    restored.load();
    assert(!restored.sessionActive && restored.lastSessionSeconds==121 && restored.dischargeSeconds==151);
    assert(restored.chargeSeconds==30 && restored.charged256==256);
    fs.failReads.insert(path);
    GmBatteryStats bad;
    bad.load();
    assert(bad.persistenceBlocked && bad.observe(4000,90*256,true,-4,1,false) && !bad.save());
    fs.failReads.clear();
    bad.load();
    assert(!bad.persistenceBlocked && !bad.sessionActive && bad.lastSessionSeconds==121);
    for (auto line : {"GMBAT2 1 2", "GMBAT1 1 2 3 4 5 3500 4100 junk",
                      "GMBAT1 0 0 0 4294967296 0 0 0", "GMBAT1 0 0 0 0 0 4500 3000"}) {
        fs.seed(path,line);
        bad.load();
        assert(bad.persistenceBlocked);
        bad.observe(4000,90*256,true,-5,50,false);
        assert(!bad.save() && !bad.resetRuntime() && *fs.files.at(path)==line);
    }
    fs.seed(path,"GMBAT1 1 2 300 420 1500 3610 4240\r\n");
    bad.load();
    assert(!bad.persistenceBlocked && !bad.sessionActive && bad.dischargeSeconds==420);
    bad.observe(4100,92*256,true,-4,1,false);
    assert(bad.save());
    bad.load();
    assert(bad.sessionActive && bad.dischargeSeconds==420 && bad.dischargeStarts==3);
}
'''


PLATEAU_HARNESS = r'''
#include "PortduinoFS.h"
#include "horizon/HorizonBatteryStats.h"
#include <cassert>
fs::FS PortduinoFS;

int main() {
    // A single CRATE spike on a falling SOC must not close the session.
    using State=GmBatteryStats::State;
    GmBatteryStats night;
    uint32_t saved=0;
    for (unsigned i=0;i<=960;++i) {
        const uint32_t now=i*30000;
        const bool changed=night.observe(3810,91*256-20*i,true,i==600?1.04f:-9.5f,now,false);
        if (i==600) {
            assert(night.sessionActive && !changed && night.state()==State::Paused);
            assert(night.remainingMinutes(44,true,1.04f)==-1);
        }
        if (night.checkpointDue(now,saved,changed)) {
            assert(night.save());
            saved=now;
        }
    }
    assert(night.sessionSeconds==28740 && !night.sessions && !night.chargeStarts);
    const auto &d = night.diagnostics();
    assert(d.spanMs==28800000 && d.dischargeMs==28740000 && d.unknownMs()==60000);
    assert(d.polls==961 && d.reversals==2 && d.rejected==1 && !d.pauseMs);
    assert(d.cadence[0]==960 && !d.gaps && !d.failures && d.saves==241);
    assert(night.dischargeStarts==1 && night.dischargeSeconds==28740 && !night.chargeSeconds);
    // An interruption invalidates a pending positive. Strong independent evidence
    // (a real SOC jump or native USB + positive rate) is covered by HARNESS.
    auto debounced=[] {
        GmBatteryStats b;
        b.observe(3800,20480,true,-4,0,false);
        b.observe(3800,20470,true,-4,30000,false);
        assert(b.save());
        assert(!b.observe(3800,20471,true,1,60000,false));
        assert(b.sessionSeconds==30 && !b.dirty);
        return b;
    };
    auto charging=debounced();
    assert(charging.observe(3810,20471,true,1,90000,false));
    assert(charging.state()==State::Charging && charging.sessions==1);
    assert(charging.diagnostics().pauseMs==30000 && charging.diagnostics().unknownMs()==30000);
    assert(charging.lastSessionSeconds==30 && charging.chargeSeconds==30 && charging.chargeStarts==1);
    for (int cause=0; cause<7; ++cause) {
        auto b=debounced();
        switch (cause) {
        case 0: b.observe(-1,-1,false,0,90000,false); break;
        case 1: b.observe(3800,20471,false,0,90000,false); break;
        case 2: b.observe(3800,20471,true,0,90000,false); break;
        case 3: assert(b.resetRuntime()); break;
        case 4: b.load(); break;
        case 5: assert(!b.observe(3800,20471,true,1,60000,false)); break;
        case 6: break;
        }
        if (cause!=5) {
            assert(!b.observe(3800,20471,true,1,cause==6?180001:120000,false));
        }
        assert(!b.sessions && !b.chargeStarts && b.sessionActive);
    }
    // No forced saves on unstable phases with unchanged on-disk data.
    auto noise=debounced();
    for (unsigned i=3;i<=120;++i) {
        const bool changed=noise.observe(3800,20470,true,i%2?-4:1,i*30000,false);
        assert(!changed && !noise.dirty && !noise.checkpointDue(i*30000,30000,changed));
    }
    assert(noise.sessionSeconds==30 && !noise.chargeStarts && noise.dischargeStarts==1);

    // Reproduce 22-06, with the same 91% -> 7% input at each cadence.
    for (int step : {1, 2, 3, 4}) {
        GmBatteryStats b;
        for (int i=0; i<=1056; ++i) {
            const int soc=91*256 - (84*256*(i/step))/(1056/step);
            b.observe(3750,soc,true,-9.5f,i*30000u,false);
            assert(b.sessionSeconds==unsigned(i/step*step*30));
            assert(b.dischargeSeconds==b.sessionSeconds);
            if (i==528) assert(b.remainingMinutes(49,true,-9.5f)==245);
        }
        assert(b.sessionSeconds==8*3600+48*60);
        const auto &diag=b.diagnostics();
        assert(diag.cadence[step-1]==1056u/step);
        assert(diag.recoveredMs==31680000u*(step-1)/step);
        assert(!diag.unknownMs() && !diag.pauseMs);
    }

    auto start = [] {
        GmBatteryStats b;
        b.observe(3800,20480,true,-4,0,false);
        b.observe(3800,20480,true,-4,30000,false);
        assert(!b.sessionSeconds && b.state()==GmBatteryStats::State::Paused);
        return b;
    };
    for (int cause=0; cause<8; ++cause) {
        auto b=start();
        switch (cause) {
        case 0: b.observe(3800,20480,true,-4,60000,true); break;
        case 1: b.observe(3800,20480,true,4,60000,false); break;
        case 2: b.observe(-1,-1,false,0,60000,false); break;
        case 3: b.observe(3800,20480,false,0,60000,false); break;
        case 4: b.observe(3800,20480,true,0,60000,false); break;
        case 5: assert(b.resetRuntime()); break;
        case 6: assert(b.save()); b.load(); break;
        case 7: b.observe(3800,20481,true,-4,60000,false); break;
        }
        assert(!b.sessionSeconds);
        b.observe(3790,20479,true,-4,90000,false);
        assert(b.sessionSeconds==(cause==7 ? 30u : 0u));
        b.observe(3780,20478,true,-4,120000,false);
        assert(b.sessionSeconds==(cause==7 ? 60u : 30u));
    }
    auto gap=start();
    gap.observe(3750,20479,true,-4,150001,false);
    assert(!gap.sessionSeconds);
    gap.observe(3750,20478,true,-4,180001,false);
    assert(gap.sessionSeconds==30);
    assert(gap.diagnostics().gaps==1 && gap.diagnostics().unknownMs()==150001);
    auto beyond=start();
    beyond.observe(3750,20479,true,-4,120001,false);
    assert(beyond.sessionSeconds==90); // drop alone, full span exceeded 120 s
    auto stale=start();
    for (unsigned i=2; i<=100; ++i) stale.observe(3800,20480,true,-4,i*30000,false);
    assert(!stale.sessionSeconds);
    stale.observe(3790,20479,true,-4,3030000,false);
    assert(stale.sessionSeconds==30); // long plateau never credited
    auto wrap=GmBatteryStats{};
    wrap.observe(3800,20480,true,-4,UINT32_MAX-44999,false);
    wrap.observe(3800,20480,true,-4,UINT32_MAX-14999,false);
    wrap.observe(3780,20478,true,-4,15000,false);
    assert(wrap.sessionSeconds==60);
}
'''


POLL_HARNESS = r'''
#include "LittleFS.h"
#include "horizon/HorizonActivity.h"
#include "horizon/HorizonBattery.h"
#include "horizon/HorizonBatteryStats.h"
#include "horizon/HorizonFuel.h"
#include "horizon/HorizonI2cBus.h"
#include <cassert>

fs::FS LittleFS;
static uint16_t soc;
static bool missing = false;
static unsigned samples = 0;
bool HorizonI2cBus::readRegister(uint8_t addr, uint8_t reg, uint8_t *data, size_t n) {
    assert(addr == 0x36 && n == 2);
    if (missing) return false;
    uint16_t word;
    switch (reg) {
    case 0x08: word = 0x12; break;
    case 0x02: word = 51200; ++samples; break;
    case 0x04: word = soc; break;
    case 0x16: assert(false); return false; // no CRATE read for the device timer
    default: assert(false); return false;
    }
    data[0] = word >> 8;
    data[1] = word & 255;
    return true;
}
struct HorizonConfig {
    uint16_t vbatScale = 1000;
    static HorizonConfig instance() { return {}; }
};
static unsigned dividerPolls = 0;
void gmBatteryPoll(GmBatteryState &st, uint16_t) { ++dividerPolls; st.percent = 80; }
#ifdef HORIZON_PANEL_35
struct HWCDC {
    inline static bool host = false;
    static bool isPlugged() { return host; }
};
#endif
struct HorizonView {
    GmDeviceRuntime uptime;
    GmBatteryState vbat;
    bool batteryProbed = false;
    uint32_t lastBatteryMs = 0;
    int battery = -1, measuredBattery = -1;
    bool radioBatteryValid = false;
    // @MY_BATTERY@
    void pollBattery(uint32_t nowMs);
};
// @POLL_BATTERY@

int main() {
    // 21 samples span ten minutes. Keep the display rounded to the same
    // percent while the raw gauge moves by one LSB per poll.
    auto replay = [](int start, int step) {
        HorizonView view;
        const auto polls=horizonActivity().batteryPolls;
        samples = 0;
        for (int i = 0; i <= 20; ++i) {
            soc = start + i * step;
            view.pollBattery(30000 * i);
            view.pollBattery(30000 * i + 29999);
        }
        assert(horizonActivity().batteryPolls-polls==21);
        assert(samples == 21 && view.myBattery() == start / 256);
        assert(view.uptime.seconds(600000)==600);
        GmDeviceRuntime reboot;
        reboot.load();
        assert(reboot.seconds(0)==600);
    };
    replay(100 * 256, 0);
    replay(80 * 256, 1);
    replay(80 * 256, -1);
    HorizonView view;
    soc = 80 * 256;
    view.pollBattery(0);
    view.radioBatteryValid = true;
    view.battery = 42; // a different estimate arrived over radio
    assert(view.myBattery()==80);
    view.radioBatteryValid = false;
    const auto errors = HorizonFuel::instance().readErrors();
    missing = true;
    view.pollBattery(30000); // divider fallback cannot confirm discharge
#if HORIZON_PANEL_RGB
    assert(view.myBattery()==-1 && dividerPolls == 0);
    view.radioBatteryValid = true;
    assert(view.myBattery()==42);
    view.radioBatteryValid = false; // no ADC reads on active RGB data pins
#else
    assert(view.myBattery()==80 && dividerPolls == 1);
#endif
    assert(HorizonFuel::instance().readErrors()==errors+1);
    view.pollBattery(60000);
    view.pollBattery(210000);
    assert(view.uptime.seconds(210000)==210);
    missing = false;
    soc=0xffff;
    view.pollBattery(240000);
    assert(!HorizonFuel::instance().rateKnown() && view.uptime.seconds(240000)==240);
}
'''


class BatterySession(unittest.TestCase):
    def run_harness(self, source, flags, extra_sources=(), legacy=False):
        root = ROOT / ("tools/audit/legacy" if legacy else "src")
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            (base / 'PortduinoFS.h').write_text(FS_STUB, encoding='utf-8')
            (base / 'LittleFS.h').write_text(FS_STUB.replace('PortduinoFS', 'LittleFS'), encoding='utf-8')
            (base / 'util').mkdir()
            (base / 'util/ILog.h').write_text('#define ILOG_INFO(...) ((void)0)\n#define ILOG_WARN(...) ((void)0)\n')
            (base / 'main.cpp').write_text(source, encoding='utf-8')
            for panel in ('35', '50'):
                exe = base / ('battery' + panel)
                subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                                *flags, '-DHORIZON_PANEL_' + panel, '-I', str(root), '-I', str(ROOT / 'src'),
                                '-I', str(ROOT / 'src/horizon'),
                                '-I', tmp, str(root / 'horizon/HorizonBatteryStats.cpp'), *extra_sources,
                                str(base / 'main.cpp'), '-o', str(exe)], check=True)
                subprocess.run([str(exe)], check=True)

    def test_resume_and_checkpoint_faults(self):
        self.run_harness(HARNESS, ['-DARCH_PORTDUINO'], legacy=True)

    def test_short_plateaus_need_confirmation_and_continuity(self):
        self.run_harness(PLATEAU_HARNESS, ['-DARCH_PORTDUINO'], legacy=True)

    def test_total_time_boot_reset_rollover_and_write_failures(self):
        self.run_harness(r'''
#include "PortduinoFS.h"
#include "horizon/HorizonBatteryStats.h"
#include <cassert>
fs::FS PortduinoFS;
int main() {
    auto &fs=PortduinoFS;
    const char *path="/horizon.uptime", *tmp="/horizon.uptime.tmp";
    GmDeviceRuntime a;
    a.load();
    a.checkpoint(30000);
    assert(!fs.exists(path));
    a.checkpoint(60500);
    assert(a.seconds(65500)==65 && *fs.files.at(path)=="HZTIME1 60 500\n");
    GmDeviceRuntime b;
    b.load();
    assert(b.seconds(0)==60 && b.seconds(500)==61);
    fs.writeLimits[tmp]=3;
    assert(!b.resetRuntime(3000) && b.seconds(3500)==64);
    fs.writeLimits.clear();
    fs.failRename.insert(tmp);
    b.checkpoint(60000);
    assert(b.saveFailed && *fs.files.at(path)=="HZTIME1 60 500\n");
    fs.failRename.clear();
    assert(b.save(60700) && !b.saveFailed);
    GmDeviceRuntime c;
    c.load();
    assert(c.seconds(800)==122);
    assert(c.resetRuntime(UINT32_MAX-1499) && c.seconds(1500)==3);
    assert(c.save(1500));
    a.load();
    assert(a.seconds(0)==3);
    for (const char *bad: {"", "HZTIME1 1 0", "HZTIME1 2 1000\n", "HZTIME1 4294967296 0\n", "HZTIME1 -1 0\n"}) {
        *fs.files.at(path)=bad;
        a.load();
        assert(a.persistenceBlocked && !a.save(60000) && *fs.files.at(path)==bad);
    }
    assert(a.resetRuntime(60000) && !a.persistenceBlocked && a.seconds(61000)==1);
}
''', ['-DARCH_PORTDUINO'])

    def test_view_polls_gauge_and_ignores_stale_rate(self):
        view = (ROOT / 'src/horizon/HorizonView.cpp').read_text(encoding='utf-8')
        start = view.index('void HorizonView::pollBattery(')
        method = view[start:view.index('\n}\n', start) + 3]
        header = (ROOT / 'src/horizon/HorizonView.h').read_text(encoding='utf-8')
        getter = next(line for line in header.splitlines() if 'int myBattery(' in line)
        self.run_harness(POLL_HARNESS.replace('// @POLL_BATTERY@', method).replace('// @MY_BATTERY@', getter),
                         ['-DHORIZON_PACKET_LINK', '-DARDUINO_USB_MODE=1', '-DHORIZON_EXTERNAL_MAX17048=1'],
                         [str(ROOT / 'src/horizon/HorizonFuel.cpp')])


if __name__ == '__main__':
    unittest.main()
