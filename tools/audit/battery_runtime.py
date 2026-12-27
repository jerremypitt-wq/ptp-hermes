"""Replay synthetic nights through the archived 2.11.25 GmBatteryStats. No firmware or hardware needed.

Run with python3 tools/audit/battery_runtime.py. The output is descriptive so
future fixes can be compared without encoding today's undercount as a contract.
"""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/build/tests"))
from test_persisted_files_runtime import FS_STUB


REPLAY = r"""
#include "PortduinoFS.h"
#include "horizon/HorizonBatteryStats.h"
#include <cstdio>
#include <cstdlib>

fs::FS PortduinoFS;

enum class Trace { drop, stale, missing, reversal, usb, restart, chatter };

void replay(int minutes, const char *label, Trace trace, int step = 1) {
    PortduinoFS.files.clear();
    GmBatteryStats b;
    b.load();
    uint32_t savedAt = 0;
    int epoch = 0;
    unsigned writes = 0;
    const int ticks = minutes * 2;
    for (int i = 0; i <= ticks; ++i) {
        // Power cut just before the sample at 5 h. No off-time added.
        if (trace == Trace::restart && i == 600) {
            b.load();
            if (b.persistenceBlocked || !b.sessionActive) std::abort();
            savedAt = 0;
            epoch = i;
        }
        const uint32_t now = 1000u + (i - epoch) * 30000u;
        const int update = i - i % step;
        const int soc = 91 * 256 - ((trace == Trace::stale || trace == Trace::chatter) ? 0 : 84 * 256 * update / ticks);
        const bool gap = trace == Trace::missing && i % 3 == 1;
        const bool positive = (trace == Trace::reversal && i == 600) || (trace == Trace::chatter && i % 2);
        // Rate magnitude only selects a phase. This is no model of cell physics.
        const float rate = positive ? 1.04f : -10.4f;
        const bool change = b.observe(gap ? -1 : 3900, gap ? -1 : soc, !gap, rate, now,
                                      trace == Trace::usb);
        if (b.checkpointDue(now, savedAt, change)) {
            if (!b.save()) std::abort();
            savedAt = now;
            ++writes;
        }
    }
    std::printf("%d,%d,%s,%u,%u,%u,%u\n", PANEL, minutes, label, b.sessionSeconds,
                b.lastSessionSeconds, b.dischargeSeconds, writes);
}

int main() {
    for (int minutes : {480, 528, 540}) {
        replay(minutes, "update_30s", Trace::drop);
        replay(minutes, "update_60s", Trace::drop, 2);
        replay(minutes, "update_90s", Trace::drop, 3);
    }
    replay(480, "flat_soc", Trace::stale);
    replay(480, "one_invalid_in_three", Trace::missing);
    replay(480, "one_positive_at_5h", Trace::reversal);
    replay(60, "alternating_rate_flat_soc", Trace::chatter);
    replay(480, "restart_at_5h", Trace::restart);
#ifdef HORIZON_PANEL_35
    replay(480, "host_present", Trace::usb);
#endif
}
"""


def main():
    with tempfile.TemporaryDirectory(prefix="hz-battery-") as directory:
        tmp = Path(directory)
        (tmp / "util").mkdir()
        (tmp / "util/ILog.h").write_text("#define ILOG_INFO(...) ((void)0)\n")
        (tmp / "PortduinoFS.h").write_text(FS_STUB)
        (tmp / "replay.cpp").write_text(REPLAY)
        print("panel,minutes,scenario,session_s,previous_s,total_discharge_s,checkpoints", flush=True)
        for panel in ("35", "50"):
            binary = tmp / ("replay-" + panel)
            subprocess.run([
                "g++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-DARCH_PORTDUINO",
                "-DHORIZON_PANEL_" + panel, "-DPANEL=" + panel,
                "-I", tmp, "-I", ROOT / "tools/audit/legacy", "-I", ROOT / "src", "-I", ROOT / "src/horizon",
                ROOT / "tools/audit/legacy/horizon/HorizonBatteryStats.cpp", tmp / "replay.cpp",
                "-o", binary,
            ], check=True)
            subprocess.run([binary], check=True)


if __name__ == "__main__":
    main()
