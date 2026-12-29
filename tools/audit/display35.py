"""CrowPanel Advance 3.5: record complete tap transitions or compare two BAT traces."""
import argparse
import csv
import math
import re
import statistics
import time
from pathlib import Path

MODES = ("base", "fast", "dma", "spi")
FIELDS = "run t mode mhz seq from to tap hold first end draw px parts pixels blocks reused".split()


def snapshot(line):
    words = line.strip().split()
    fields = [word.partition("=") for word in words[2:]]
    if words[:2] != ["HZSC/1", "SCREEN"] or [key for key, _, _ in fields] != FIELDS:
        raise ValueError("Unexpected SCREEN response")
    row = {}
    for key, _, value in fields:
        if key in ("run", "mode"):
            row[key] = value
        elif re.fullmatch(r"[0-9]{1,10}", value) and int(value) <= 0xffffffff:
            row[key] = int(value)
        else:
            raise ValueError("Invalid SCREEN number")
    if (not re.fullmatch(r"[0-9a-f]{8}", row["run"]) or row["mode"] not in MODES
            or row["mhz"] != (80 if row["mode"] == "spi" else 40)
            or row["tap"] not in (0, 1) or row["first"] > row["end"]):
        raise ValueError("Invalid SCREEN values")
    return row


class Samples:
    def __init__(self, initial):
        self.initial = initial
        self.seq = initial["seq"]
        self.rows = []

    def add(self, row):
        if any(self.initial[key] != row[key] for key in ("run", "mode")):
            raise ValueError("Device restarted or test mode changed")
        if row["seq"] == self.seq:
            return False
        if row["seq"] != (self.seq + 1) % 2**32:
            raise ValueError("Missed a transition. Repeat more slowly")
        self.seq = row["seq"]
        if row["tap"]:
            self.rows.append(row)
            return True
        return False


def battery(path):
    # BAT discharge current is positive. Timestamp-weighted trapezoids also
    # work with irregular intervals. Never infer current from fuel-gauge %.
    with path.open(encoding="utf-8-sig", newline="") as f:
        data = csv.reader(f)
        if next(data, []) != ["s", "mA", "V"]:
            raise ValueError("Expected columns s,mA,V")
        start = prior = None
        charge = energy = 0.
        for line in data:
            t, current, volts = map(float, line)
            if not all(map(math.isfinite, (t, current, volts))) or current < 0 or volts <= 0:
                raise ValueError("Expected finite discharge samples")
            if prior is not None:
                delta = t - prior[0]
                if delta <= 0:
                    raise ValueError("Timestamps must increase")
                charge += (current + prior[1]) * delta / 2
                energy += (current * volts + prior[1] * prior[2]) * delta / 2
            else:
                start = t
            prior = t, current, volts
    if prior is None or prior[0] == start:
        raise ValueError("Need at least two samples")
    duration = prior[0] - start
    return duration, charge / duration, energy / 3600


def request(link, mode=None):
    link.write(("HZSC/1 SCREEN" + (" " + mode if mode else "") + "\n").encode("ascii"))
    end = time.monotonic() + 3
    while time.monotonic() < end:
        line = link.readline(512)
        if line.startswith(b"HZSC/1 ERROR SCREEN"):
            raise ValueError("Mode unavailable. Return to the main menu and close dialogs")
        if line.startswith(b"HZSC/1 SCREEN ") and line.endswith(b"\n"):
            return snapshot(line.decode("ascii"))
    raise ValueError("No SCREEN response on the selected port")


def connect(args):
    import serial
    link = serial.Serial(port=None, baudrate=115200, timeout=.25, write_timeout=2)
    link.port = args.port
    link.dtr = link.rts = False
    return link


def select(link, mode):
    initial = request(link, mode)
    if initial["mode"] != mode:
        raise ValueError("Requested mode not active")
    return initial


def capture(args):
    with connect(args) as link, args.output.open("x", encoding="utf-8", newline="") as f:
        writer = csv.DictWriter(f, FIELDS)
        writer.writeheader()
        request(link)  # require a compatible endpoint before switching
        samples = None
        try:
            samples = Samples(select(link, args.mode))
            print("Режим", args.mode, "· откройте нужный раздел и вернитесь в меню. Ctrl+C завершает запись.")
            until = time.monotonic() + (min(55, args.seconds) if args.mode == "spi" else args.seconds)
            while time.monotonic() < until:
                time.sleep(.35)
                row = request(link)
                if samples.add(row):
                    writer.writerow(row)
                    f.flush()
        except KeyboardInterrupt:
            pass
        finally:
            if args.mode != "fast":
                try:
                    # An interrupted read may have left a snapshot in the UART.
                    link.reset_input_buffer()
                    request(link, "fast")
                    if request(link)["mode"] != "fast":
                        raise ValueError("Restore failed")
                except (OSError, ValueError):
                    print("Не удалось вернуть fast. Для возврата перезапустите КПК. SPI ограничен 60 с.")
    if samples is None:
        raise ValueError("No tap transitions captured")
    routes = sorted({(s["from"], s["to"]) for s in samples.rows})
    if not routes:
        raise ValueError("No tap transitions captured")
    for a, b in routes:
        arr = [s for s in samples.rows if (s["from"], s["to"]) == (a, b)]
        times = sorted(s["end"] for s in arr)
        print(f"{a} → {b}  n={len(arr)}  отпускание → конец, мс  "
              f"медиана {statistics.median(times):g}  p95 {times[math.ceil(len(arr)*.95)-1]}  "
              f"от касания, мс {statistics.median(s['hold'] + s['end'] for s in arr):g}  "
              f"пикселей {statistics.median(s['px'] for s in arr):g}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("capture")
    c.add_argument("port")
    c.add_argument("mode", choices=MODES)
    c.add_argument("output", type=Path)
    c.add_argument("--seconds", type=int, default=120)
    m = sub.add_parser("set")
    m.add_argument("port")
    m.add_argument("mode", choices=MODES)
    p = sub.add_parser("bat")
    p.add_argument("before", type=Path)
    p.add_argument("after", type=Path)
    try:
        args = parser.parse_args()
        if args.cmd == "capture":
            if args.seconds < 1:
                parser.error("Duration must be positive")
            capture(args)
        elif args.cmd == "set":
            with connect(args) as link:
                request(link)
                print(select(link, args.mode))
        else:
            a, b = battery(args.before), battery(args.after)
            for path, (seconds, ma, mwh) in [(args.before,a),(args.after,b)]:
                print(f"{path}  {seconds:g} с  {ma:.3f} мА  {mwh:.4f} мВт·ч")
            if abs(a[0] - b[0]) > .01 * a[0] or a[1] <= 0:
                parser.error("Use equal durations (±1%) and nonzero baseline current")
            print(f"Изменение среднего тока {(b[1] / a[1] - 1) * 100:+.2f}%")
    except (ValueError, OSError, ImportError) as e:
        parser.error(str(e))


if __name__ == "__main__":
    main()
