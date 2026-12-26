"""Compare the original 16-row FIFO with the production 5-inch log mirror.

Input is a local Service Center capture. The replay uses a fixed request cadence,
not wall-clock UART timing. Only aggregate counters leave the process.
"""
import argparse
from collections import Counter, deque
import json
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
ROW = re.compile(rb"^\[\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}Z\] ((?:DEBUG|INFO|WARN|ERROR|CRITICAL)\s*\| .*)$")
FINAL = re.compile(rb"\bHZWP (?:rx|tx) .*? type=5\b")

STUB = r"""
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
using portMUX_TYPE=int;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
struct Print {
    virtual size_t write(uint8_t)=0;
    virtual size_t write(const uint8_t *,size_t)=0;
};
struct { void write(const uint8_t *, size_t) {} } Serial;
struct {
    int availableForWrite() const {return 128;}
    size_t write(const uint8_t *bytes, size_t n) {
        std::cout.write(reinterpret_cast<const char*>(bytes), n);
        return n;
    }
} serviceUsb;
"""
MAIN = r"""
int main() {
    unsigned every = 0;
    std::string row;
    if (!(std::cin >> every) || !every) return 1;
    std::getline(std::cin, row);
    unsigned count = 0;
    while (std::getline(std::cin, row)) {
        row += '\n';
        uartLog.write(reinterpret_cast<const uint8_t*>(row.data()), row.size());
        if (++count % every == 0) sendLogBatch();
    }
    for (unsigned i=0; i<16; ++i) sendNextLogLine();
    uint32_t lost=0, cut=0;
    uartLog.losses(lost,cut);
    std::cout << "counters " << lost << " " << cut << "\n";
}
"""


def count(row, stats):
    stats["rows"] += 1
    if b"HZLEDGER " in row:
        for change in ("credit", "debit"):
            if b"change=" + change.encode() in row:
                stats[change] += 1
    if FINAL.search(row):
        stats["final_ack"] += 1
    if row.startswith((b"ERROR ", b"CRITICAL ")):
        stats["errors"] += 1


def replay(path, every):
    source = (ROOT / "src/horizon/HorizonUsbService.cpp").read_text(encoding="utf-8")
    start = source.index("class UartLogMirror")
    end = source.index("\n#endif", source.index("void sendLogBatch()", start))
    incoming = Counter(rows=0, credit=0, debit=0, final_ack=0, errors=0)
    old, new = incoming.copy(), incoming.copy()
    fifo = deque()
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)
        (work / "mirror.cpp").write_text(STUB + source[start:end] + MAIN, encoding="utf-8")
        subprocess.run(["g++", "-std=c++17", "mirror.cpp", "-o", "mirror"], cwd=work, check=True)
        rows = bytearray(f"{every}\n".encode())
        with path.open("rb") as capture:
            for line in capture:
                match = ROW.fullmatch(line.rstrip(b"\r\n"))
                if not match:
                    continue
                row = match[1]
                count(row, incoming)
                rows.extend(row + b"\n")
                if len(fifo) == 16:
                    fifo.popleft()
                    old["lost"] += 1
                old["cut"] += int(len(row) > 223)
                fifo.append(row[:223])
                if incoming["rows"] % every == 0:
                    count(fifo.popleft(), old)
        if not incoming["rows"]:
            raise ValueError("No timestamped diagnostic rows in this capture")
        for row in fifo:
            count(row, old)
        output = subprocess.run([str(work / "mirror")], input=rows, stdout=subprocess.PIPE, check=True)
        for frame in output.stdout.split(b"\n"):
            if frame.startswith(b"HZSC/1 LOG "):
                count(frame.removeprefix(b"HZSC/1 LOG "), new)
            elif frame.startswith(b"counters "):
                _, lost, cut = frame.split()
                new.update(lost=int(lost), cut=int(cut))
    if new["rows"] + new["lost"] != incoming["rows"]:
        raise ValueError("Inconsistent UART replay counters")
    return dict(rows_per_request=every, source=incoming, original_fifo=old, current=new)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("--every", type=int, choices=range(1, 17), default=4)
    args = parser.parse_args()
    print(json.dumps(replay(args.capture, args.every), indent=2))
