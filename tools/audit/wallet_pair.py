"""Read-only comparison of two Service Center summaries. No device I/O."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from service_center.usb_diagnostics import _PATH, _safe_events, radio_counts

# 2.11.9 measures from request creation, potentially before the first
# accepted PROBE. This is a lower bound, never a proof of timely delivery.
PROBE_REFERENCE_MS = 30000
FRAMES = ("", "Prepare", "Ready", "Commit", "Receipt", "FinalAck", "Reject",
          "StatusQuery", "Probe", "ProbeReply", "ProbeWithComment", "ProbeWithCommentReply")
RESULTS = ("Handled", "Malformed", "WrongPeer", "LedgerRejected", "StorageUncertain", "NoResponse")


def _observations(events, side, start, finish):
    # Sender-local time to first matching response. Repeated starts are
    # included in elapsed time, not counted as separate transactions.
    begin = None
    for event in events:
        if event["side"] != side:
            continue
        if begin is None and event["kind"] == "tx" and event["queued"] and event["frame"] == start:
            begin = event["ms"]
        if begin is not None and event["kind"] == "rx" and event["frame"] == finish:
            return event["ms"] - begin
    return None


def _percentiles(samples):
    ordered = sorted(samples)
    n = len(ordered)
    return dict(n=n, **{f"p{p}_ms": ordered[(n*p+99)//100-1] if n else None for p in (50,95)})


def _chain(events, sender, probe):
    # Compare subsequences separately. Device clocks need not agree.
    frames = (probe, probe + "Reply", "Prepare", "Ready", "Commit", "Receipt", "FinalAck")
    progress = {}
    for side in ("A", "B"):
        index = 0
        for event in events:
            if event["side"] != side or event["kind"] == "ledger":
                continue
            outbound = (side == sender) == (index % 2 == 0)
            if (event["kind"] == "tx") != outbound or not event.get("queued", True):
                continue
            if event["frame"] == frames[index]:
                index += 1
                if index == len(frames):
                    break
        progress[side] = frames[index] if index < len(frames) else None
    return progress


def _metrics(events, sender, probe):
    local = [e for e in events if e["side"] == sender]
    queued = Counter(e["frame"] for e in local if e.get("queued"))
    waiting = _chain(events, sender, probe)
    delay = _observations(events, sender, probe, probe + "Reply")
    late = delay is not None and delay >= PROBE_REFERENCE_MS
    return dict(sender=sender, probe_reply_ge_30s=late, next_unobserved=waiting, both_traces_complete=not any(waiting.values()),
                sender_queued=sum(queued.values()),
                sender_repeated_frames=sum(n - 1 for n in queued.values()),
                sender_not_queued=sum(e.get("queued") is False for e in local))


def compare(first, second):
    # t is local uptime. Never order or subtract timestamps across devices.
    devices = {}
    groups = defaultdict(list)
    paths_by_tag = defaultdict(list)
    for side, lines in (("A", first), ("B", second)):
        boots, keys = [], Counter()
        paths = defaultdict(Counter)
        radio = None
        radio_keys = set(radio_counts(""))
        previous = None
        session = 0
        for line in lines:
            path = _PATH.fullmatch(line.rstrip()) if len(line) < 100 else None
            if path and int(path[4]) <= 600:
                frame_name = FRAMES[int(path[2])]
                paths_by_tag[path[1]].append(dict(side=side, frame=frame_name, event=path[3], elapsed_s=int(path[4])))
                path_counts = paths[frame_name]
                path_counts[path[3]] += 1
                if path[3] == "start":
                    path_counts["latest_start_s"] = max(path_counts["latest_start_s"], int(path[4]))
                continue
            if len(line) <= 1024 and line.startswith("HZRADIO "):
                items = [token.partition("=") for token in line.split()[1:]]
                if (len(items) == len(radio_keys) and {k for k, _, _ in items} == radio_keys and
                        all(v.isascii() and v.isdigit() and len(v) <= 10 for _, _, v in items)):
                    radio = {k: int(v) for k, _, v in items}
                continue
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
        devices[side] = dict(boundaries=boots, key_requests=dict(keys), radio=radio, transport=dict(paths))

    timings = {side: {"probe_reply": [], "prepare_receipt": []} for side in devices}
    attempts = {side: Counter() for side in devices}
    coverage = {side: dict(tags=0, both_traces_complete=0, probe_reply_ge_30s=0, sender_queued=0,
                           sender_repeated_frames=0, sender_not_queued=0) for side in devices}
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
        # A conflicting direction for another phase also makes the short
        # correlation tag unsuitable, even if only one probe was captured.
        if len(origins) == 1:
            origin, probe = next(iter(origins))
            for src, frame in traffic:
                if ((frame in ("Prepare", "Commit", "FinalAck") and src != origin)
                        or (frame in ("Ready", "Receipt") and src == origin)
                        or (frame in ("ProbeReply", "ProbeWithCommentReply")
                            and (src == origin or frame != probe + "Reply"))):
                    flags.add("conflicting_direction")
        ambiguous = "conflicting_direction" in flags or len(origins) > 1 or any(len(s) > 1 for s in sessions.values())
        if ambiguous:
            flags.add("ambiguous_tag_or_restart")
        metrics = None
        if not ambiguous and len(origins) == 1:
            sender, probe = next(iter(origins))
            metrics = _metrics(events, sender, probe)
            totals = coverage[sender]
            totals["tags"] += 1
            for key in totals:
                if key != "tags":
                    totals[key] += metrics[key]
            for metric, start, finish in (("probe_reply", probe, probe + "Reply"),
                                          ("prepare_receipt", "Prepare", "Receipt")):
                if not traffic.get((sender, start), {}).get("queued"):
                    continue
                attempts[sender][metric] += 1
                elapsed = _observations(events, sender, start, finish)
                if elapsed is not None:
                    timings[sender][metric].append(elapsed)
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
        traces.append(dict(tag=tag, metrics=metrics, flags=sorted(flags), counts=counts, events=events,
                           transport=[] if ambiguous else paths_by_tag.get(tag, [])))
    for side, samples in timings.items():
        devices[side]["coverage"] = coverage[side]
        devices[side]["observed"] = {
            key: dict(**_percentiles(values), started=attempts[side][key],
                      response_not_observed=attempts[side][key] - len(values))
            for key, values in samples.items()}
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
