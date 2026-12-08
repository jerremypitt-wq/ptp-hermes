"""Host regression for the real MAX17048 driver used by Horizon OS.

The fake I2C backend replaces only the LGFX bus boundary; the production
GermesFuel.cpp is compiled unchanged so register decoding and recovery stay
covered without a physical panel.
"""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class Max17048Runtime(unittest.TestCase):
    def test_driver_decodes_values_and_recovers_after_bus_faults(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ is not installed")
        with tempfile.TemporaryDirectory(prefix="horizon-max17048-") as directory:
            tmp = Path(directory)
            (tmp / "germes").mkdir()
            (tmp / "util").mkdir()
            fake_target = "#pragma once\n#define GERMES_UI 1\n#define GERMES_HAS_EXTERNAL_FUEL 1\n"
            (tmp / "germes_target.h").write_text(fake_target, encoding="utf-8")
            (tmp / "germes" / "germes_target.h").write_text(fake_target, encoding="utf-8")
            (tmp / "germes" / "GermesFuel.h").write_text(
                (ROOT / "src/germes/GermesFuel.h").read_text(encoding="utf-8"),
                encoding="utf-8",
            )
            (tmp / "germes" / "GermesHardware.h").write_text("#pragma once\n", encoding="utf-8")
            production_source = tmp / "GermesFuel.cpp"
            production_source.write_text(
                (ROOT / "src/germes/GermesFuel.cpp").read_text(encoding="utf-8"),
                encoding="utf-8",
            )
            (tmp / "germes" / "GermesI2cBus.h").write_text(
                "#pragma once\n#include <cstdint>\n#include <cstddef>\n"
                "namespace GermesI2cBus { bool readRegister(uint8_t,uint8_t,uint8_t*,size_t); }\n",
                encoding="utf-8",
            )
            (tmp / "util" / "ILog.h").write_text(
                "#pragma once\n#define ILOG_INFO(...) ((void)0)\n"
                "#define ILOG_WARN(...) ((void)0)\n#define ILOG_ERROR(...) ((void)0)\n",
                encoding="utf-8",
            )
            harness = tmp / "max17048_harness.cpp"
            harness.write_text(r'''
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include "germes/GermesFuel.h"

namespace {
uint16_t regs[256] = {};
bool failAll = false;
int failReg = -1;
void setReg(uint8_t reg, uint16_t value) { regs[reg] = value; }
}

namespace GermesI2cBus {
bool readRegister(uint8_t address, uint8_t reg, uint8_t *data, size_t size) {
    std::fprintf(stderr, "readRegister addr=%02x reg=%02x size=%zu failAll=%d failReg=%d\\n", address, reg, size, failAll, failReg);
    if (address != 0x36 || failAll || failReg == reg || !data || size != 2)
        return false;
    data[0] = static_cast<uint8_t>(regs[reg] >> 8);
    data[1] = static_cast<uint8_t>(regs[reg] & 0xFF);
    return true;
}
}

int main() {
    auto &fuel = GermesFuel::instance();
    setReg(0x08, 0x1234); // valid MAX17048 VERSION
    setReg(0x02, 0xB900); // 3700 mV
    setReg(0x04, 0x4B00); // 75 %
    setReg(0x16, 0xFFFB); // -5 * 0.208 = -1.04 %/h

    assert(fuel.begin());
    assert(fuel.present());
    assert(fuel.percent() == -1); // begin probes only; poll supplies measurements
    assert(fuel.poll());
    assert(fuel.present());
    assert(fuel.milliVolts() == 3700);
    assert(fuel.percent() == 75);
    assert(fuel.rateKnown());
    assert(std::fabs(fuel.percentPerHour() + 1.04f) < 0.001f);

    // Invalid cell voltage clears stale measurements and marks the chip absent.
    setReg(0x02, 0xFFFF);
    assert(!fuel.poll());
    assert(!fuel.present());
    assert(fuel.milliVolts() == -1);
    assert(fuel.percent() == -1);
    assert(!fuel.rateKnown());

    // A later poll re-probes VERSION and recovers without reboot.
    setReg(0x02, 0xB900);
    assert(fuel.poll());
    assert(fuel.present());
    assert(fuel.milliVolts() == 3700);

    // Invalid SOC is unknown, not a fabricated 0/100 percent.
    setReg(0x04, 0xFFFF);
    assert(fuel.poll());
    assert(fuel.milliVolts() == 3700);
    assert(fuel.percent() == -1);

    // CRATE failure invalidates only the rate, not valid voltage/SOC data.
    setReg(0x04, 0x4B00);
    failReg = 0x16;
    assert(fuel.poll());
    assert(fuel.percent() == 75);
    assert(!fuel.rateKnown());
    failReg = -1;

    // Total bus failure clears stale values; restoring the bus re-discovers MAX.
    failAll = true;
    assert(!fuel.poll());
    assert(!fuel.present());
    assert(fuel.percent() == -1);
    failAll = false;
    assert(fuel.poll());
    assert(fuel.present());
    assert(fuel.milliVolts() == 3700);

    // Missing/invalid VERSION is a clean "not installed" result.
    setReg(0x08, 0x0000);
    assert(!fuel.begin());
    assert(!fuel.present());
    assert(fuel.percent() == -1);
    return 0;
}
''', encoding="utf-8")
            binary = tmp / "max17048-test"
            command = [
                cxx, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                "-DGERMES_UI=1", "-DGERMES_HAS_EXTERNAL_FUEL=1",
                "-I", str(tmp), "-I", str(ROOT / "src"),
                str(production_source), str(harness),
                "-o", str(binary),
            ]
            built = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            ran = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)


if __name__ == "__main__":
    unittest.main()
