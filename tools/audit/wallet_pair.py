"""Read-only comparison of two Service Center summaries. No device I/O."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from service_center.usb_diagnostics import _safe_events

FRAMES = ("", "Prepare", "Ready", "Commit", "Receipt", "FinalAck", "Reject",
          "StatusQuery", "Probe", "ProbeReply", "ProbeWithComment", "ProbeWithCommentReply")
RESULTS = ("Handled", "Malformed", "WrongPeer", "LedgerRejected", "StorageUncertain", "NoResponse")


def compare(first, second):
    # t is local uptime. Never order or subtract timestamps across devices.
    devices = {}
    groups = defaultdict(list)
    for side, lines in (("A", first), ("B", second)):
        boots, keys = [], Counter()
        previous = None
        session = 0
        for line in lines:
            if len(line) > 1024 or not line.startswith(("HZBOOT ", "HZKEY ", "HZWP ")):
                continue
            for event in _safe_events(line):
                if event != line.rstrip():
                    continue
                parts = event.split()
                fields = dict(p.split("=", 1) for p in parts if "=" in p)
                tick = int(fields["t"])
                if parts[0] == "HZBOOT" or (previous is not None and tick < previous):
                    session += 1
                    boots.append(dict(session=session, elf=parts[-1] if parts[0] == "HZBOOT" else None))
                previous = tick
                if parts[0] == "HZKEY":
                    keys["queued" if fields["queued"] == "1" else "not_queued"] += 1
                elif parts[0] == "HZWP":
                    kind = parts[1]
                    entry = dict(side=side, session=session, ms=tick, kind=kind)
                    if kind == "ledger":
                        entry.update(result=RESULTS[int(fields["result"])], reply=bool(int(fields["reply"])))
                    else:
                        entry["frame"] = FRAMES[int(fields["type"])]
                        if kind == "tx":
                            entry["queued"] = bool(int(fields["queued"]))
                    groups[fields["tag"]].append(entry)
        devices[side] = dict(boundaries=boots, key_requests=dict(keys))

    traces = []
    for tag, events in groups.items():
        sessions = defaultdict(set)
        traffic = defaultdict(Counter)
        origins = set()
        flags = set()
        for event in events:
            side, kind = event["side"], event["kind"]
            sessions[side].add(event["session"])
            if kind == "ledger":
                if event["result"] != "Handled":
                    flags.add(side + ":" + event["result"])
                continue
            source = side if kind == "tx" else ("A" if side == "B" else "B")
            frame = event["frame"]
            if frame in ("Probe", "ProbeWithComment"):
                origins.add((source, frame))
            label = "rx" if kind == "rx" else ("queued" if event["queued"] else "not_queued")
            traffic[(source, frame)][label] += 1
        ambiguous = len(origins) > 1 or any(len(s) > 1 for s in sessions.values())
        if ambiguous:
            flags.add("ambiguous_tag_or_restart")
        counts = []
        for (src, frame), data in sorted(traffic.items()):
            counts.append(dict(source=src, frame=frame, **data))
            if data["not_queued"]:
                flags.add(src + ":" + frame + ":not_queued")
            if not ambiguous:
                if data["queued"] and not data["rx"]:
                    flags.add(src + ":" + frame + ":rx_not_observed")
                if data["rx"] and not data["queued"]:
                    flags.add(src + ":" + frame + ":tx_not_observed")
        traces.append(dict(tag=tag, flags=sorted(flags), counts=counts, events=events))
    return dict(devices=devices, traces=traces)


def main():
    parser = argparse.ArgumentParser(description="Сопоставить две обезличенные сводки одного испытания")
    parser.add_argument("first", type=Path)
    parser.add_argument("second", type=Path)
    args = parser.parse_args()
    try:
        if args.first.samefile(args.second):
            parser.error("Нужны сводки двух разных устройств")
        with args.first.open(encoding="utf-8-sig") as a, args.second.open(encoding="utf-8-sig") as b:
            result = compare(a, b)
    except (OSError, UnicodeError):
        parser.error("Не удалось прочитать сводки UTF-8")
    print(json.dumps(result, indent=2))
    return 0 if result["traces"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
