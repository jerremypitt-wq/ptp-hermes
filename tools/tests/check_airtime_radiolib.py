#!/usr/bin/env python3
"""Compare math with the exact pinned RadioLib SX126x method, using host stubs.

Pass the pinned SX126x.cpp path; the surrounding test script fetches it from
GitHub into a temporary directory. This extracts the LoRa branch verbatim and
checks it with small dummy parameter structures; it does NOT instantiate a
radio, test a driver or prove legal compliance. Its uint32 intermediate can
overflow at very large preambles, so the comparison is limited to <=1024.
"""
from pathlib import Path
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
EXPECTED_SHA256 = "ce262173efb1f4a3de6cec4894f985c4ff99885645f7385592c367605fc26f85"


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: check_airtime_radiolib.py <pinned-SX126x.cpp>")
    cxx = shutil.which("g++")
    if not cxx:
        raise SystemExit("g++ unavailable")
    raw = Path(sys.argv[1]).read_bytes().replace(b"\r\n", b"\n")
    if hashlib.sha256(raw).hexdigest() != EXPECTED_SHA256:
        raise SystemExit("unexpected RadioLib source checksum; do not compare against an unpinned version")
    text = raw.decode("utf-8")
    method = text.index("RadioLibTime_t SX126x::calculateTimeOnAir(")
    start = text.index("    case RADIOLIB_MODEM_LORA: {\n", method)
    end = text.index("    case RADIOLIB_MODEM_FSK: {\n", start)
    body = text[start:end]
    body = body[len("    case RADIOLIB_MODEM_LORA: {\n"):]
    assert body.endswith("    }\n"), "unexpected upstream method structure"
    body = body[:-len("    }\n")]

    harness = r'''
#include "horizon/HzLoRaAirtime.h"
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <initializer_list>

struct DataRate { struct { uint8_t spreadingFactor, codingRate; float bandwidth; } lora; };
struct PacketConfig { struct { uint16_t preambleLength; bool crcEnabled, implicitHeader, ldrOptimize; } lora; };
static uint32_t pinnedReference(DataRate dr, PacketConfig pc, size_t len) {
REFERENCE_BODY_HERE
}
int main() {
    size_t checked = 0;
    for (uint32_t bw : {125000u, 250000u, 500000u})
        for (uint8_t sf = 7; sf <= 12; ++sf)
            for (uint8_t cr = 5; cr <= 8; ++cr)
                for (uint16_t preamble : {uint16_t(1), uint16_t(8), uint16_t(12), uint16_t(1024)})
                    for (unsigned flags = 0; flags < 8; ++flags)
                        for (size_t length = 1; length <= 255; ++length) {
                            HzLoRaAirtimeParams p;
                            p.bandwidthHz = bw;
                            p.spreadingFactor = sf;
                            p.codingRateDenominator = cr;
                            p.preambleSymbols = preamble;
                            p.header = (flags & 1) ? HzLoRaAirtimeParams::Header::Implicit : HzLoRaAirtimeParams::Header::Explicit;
                            p.crc = (flags & 2) ? HzLoRaAirtimeParams::Switch::On : HzLoRaAirtimeParams::Switch::Off;
                            p.lowDataRateOptimize = (flags & 4) ? HzLoRaAirtimeParams::Switch::On : HzLoRaAirtimeParams::Switch::Off;
                            DataRate dr{};
                            dr.lora.spreadingFactor = sf;
                            dr.lora.codingRate = cr;
                            dr.lora.bandwidth = bw / 1000.0f;
                            PacketConfig pc{};
                            pc.lora.preambleLength = preamble;
                            pc.lora.crcEnabled = (flags & 2) != 0;
                            pc.lora.implicitHeader = (flags & 1) != 0;
                            pc.lora.ldrOptimize = (flags & 4) != 0;
                            uint64_t actual = 0;
                            assert(HzLoRaAirtime::estimateUs(p, length, actual));
                            assert(actual == pinnedReference(dr, pc, length));
                            ++checked;
                        }
    assert(checked == 587520);
    std::puts("Pinned RadioLib SX126x mathematical branch matched 587520 inputs; no radio test");
}
'''.replace("REFERENCE_BODY_HERE", body)
    with tempfile.TemporaryDirectory(prefix="gm-airtime-radio-ref-") as directory:
        root = Path(directory)
        source = root / "reference.cpp"
        binary = root / "reference"
        source.write_text(harness, encoding="utf-8")
        flags = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror", "-O1"]
        env = os.environ.copy()
        if env.get("HORIZON_RADIO_SANITIZE") == "1":
            flags += ["-g", "-fno-pie", "-no-pie", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
            env["ASAN_OPTIONS"] = "detect_leaks=1:halt_on_error=1"
            env["UBSAN_OPTIONS"] = "halt_on_error=1"
        result = subprocess.run([cxx, *flags, "-I", str(ROOT / "src"), str(ROOT / "src/horizon/HzLoRaAirtime.cpp"),
                                 str(source), "-o", str(binary)], capture_output=True, text=True)
        if result.returncode:
            raise SystemExit(result.stdout + result.stderr)
        result = subprocess.run([str(binary)], capture_output=True, text=True, env=env)
        if result.returncode:
            raise SystemExit(result.stdout + result.stderr)
        print(result.stdout.strip())


if __name__ == "__main__":
    main()
