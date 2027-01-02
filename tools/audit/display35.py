"""CrowPanel Advance 3.5: record complete tap transitions over USB."""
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
    except (ValueError, OSError, ImportError) as e:
        parser.error(str(e))


if __name__ == "__main__":
    main()
