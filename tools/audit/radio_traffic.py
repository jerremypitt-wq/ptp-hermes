"""Read-only aggregation of Router and PacketAPI events. No raw fields in output."""
import argparse
from datetime import datetime, timedelta
from collections import Counter, OrderedDict
import json
from pathlib import Path
import re

SGR = re.compile(r"\x1b\[[0-9;]{0,20}m")
STAMP = re.compile(r"^\[(\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3})Z\] ", re.ASCII)
WALLET_TX = re.compile(r"HZTX packet=([0-9a-fA-F]{8}) tag=[0-9a-fA-F]{8} type=([1-9]|10|11)")
ADMIT = re.compile(r"HZQ packet=([0-9a-fA-F]{8}) result=0 free=([0-9]{1,3}) max=([0-9]{1,3})")
LINE = re.compile(r"^(?:DEBUG|INFO|WARN|ERROR)\s*\|\s*[0-9?:]{8} (\d{1,10}) "
                  r"(?:\[(Router|PacketAPI|RadioIf|DeviceUI)\] )?(.*)$")
HEX = r"0x([a-fA-F0-9]{8})"
PACKET = re.compile(r"(PACKET FROM QUEUE|handleReceived\(USER\)|Started Tx|decoded message) "
                    r"\(id=" + HEX + " fr=" + HEX + " to=" + HEX +
                    r", transport = [0-9]+, WantAck=([01]), HopLim=[0-9]+ .*")
PORT = re.compile(r" Portnum=([0-9]{1,5})(?: |\))")
ROUTER = re.compile(r"(Send retransmission|Reliable send failed, return nak) fr=" + HEX +
                    ",to=" + HEX + ",id=" + HEX + r"(, tries left=[0-9]+)?")
PORTS = {1: "text", 3: "position", 4: "nodeinfo", 5: "routing", 67: "telemetry", 256: "private"}
BROADCAST = 0xffffffff
MILLISECOND = timedelta(milliseconds=1)


def analyze(lines):
    counts = Counter()
    ports = {kind: Counter() for kind in ("api_requests", "decoded_rx", "local_broadcast_ack",
                                         "matched_broadcast_retries", "matched_broadcast_failures")}
    pending = OrderedDict()
    # Associate only local, queued probe replies with their first observed TX.
    # PC arrival times include USB buffering and do not measure time on air.
    replies = OrderedDict()
    waits = []
    previous = None
    for raw in lines:
        if len(raw) > 1024:
            continue
        text = SGR.sub("", raw).strip()
        stamp = STAMP.match(text)
        received = None
        if stamp:
            try:
                received = datetime.fromisoformat(stamp[1])
            except ValueError:
                continue
            text = text[stamp.end():]
        if text.startswith(("HZCAP connected ", "HZCAP run=", "HZCAP gap ", "ESP-ROM:", "HZBOOT ")):
            pending.clear()
            replies.clear()
            previous = None
            continue
        line = LINE.fullmatch(text)
        if not line:
            continue
        tick, source, body = int(line[1]), line[2], line[3]
        if source is None and not body.startswith(("Started Tx (", "HZBOOT ")):
            continue
        if (previous is not None and tick < previous) or body.startswith("HZBOOT "):
            replies.clear()
            pending.clear()
        previous = tick
        while replies and tick - next(iter(replies.values()))[0] > 600:
            replies.popitem(last=False)
        if source == "PacketAPI":
            tx = WALLET_TX.fullmatch(body)
            if tx:
                mid = int(tx[1], 16)
                if mid in replies:
                    replies[mid][1] = False  # ambiguous packet ID
                elif mid and tx[2] in ("9", "11"):
                    if len(replies) == 512:
                        replies.popitem(last=False)
                    replies[mid] = [tick, None]
                continue
            admit = ADMIT.fullmatch(body)
            if admit:
                reply = replies.get(int(admit[1], 16))
                if reply and 0 < int(admit[3]) <= 255 and int(admit[2]) <= int(admit[3]):
                    reply[1] = received if reply[1] is None and received else False
                continue
        # The local placeholder sender (zero) is resolved only after Router
        # schedules retries. Never match by packet ID alone or across boots.
        while pending and next(iter(pending.values()))[0] + 600 < tick:
            pending.popitem(last=False)
        event = ROUTER.fullmatch(body) if source == "Router" else None
        if event:
            retry = event[1] == "Send retransmission"
            if bool(event[5]) != retry:
                continue
            sender, target, mid = (int(event[k], 16) for k in (2, 3, 4))
            kind = "retries" if retry else "failures"
            counts[kind] += 1
            if target == BROADCAST:
                counts["broadcast_" + kind] += 1
                key = (sender, mid)
                if key in pending and pending[key][1]:
                    ports["matched_broadcast_" + kind][pending[key][1]] += 1
                    if not retry:
                        del pending[key]
            continue
        packet = PACKET.fullmatch(body)
        if not packet:
            continue
        action = packet[1]
        mid, sender, target = (int(packet[k], 16) for k in (2, 3, 4))
        broadcast = target == BROADCAST
        if source in (None, "RadioIf") and action == "Started Tx":
            reply = replies.pop(mid, None)
            if reply and reply[1] and received and not broadcast:
                elapsed = (received - reply[1]) // MILLISECOND
                if 0 <= elapsed <= 600000:
                    waits.append(elapsed)
            counts["tx"] += 1
            if broadcast:
                counts["broadcast_tx"] += 1
                counts["broadcast_tx_want_ack"] += int(packet[5])
            continue
        match = PORT.search(body)
        if not match:
            continue
        port = PORTS.get(int(match[1]), "other")
        if source == "Router" and action == "decoded message":
            ports["decoded_rx"][port] += 1
        elif source == "PacketAPI" and action == "PACKET FROM QUEUE":
            ports["api_requests"][port] += 1
        elif source == "PacketAPI" and action == "handleReceived(USER)" and broadcast and mid:
            key = (sender, mid)
            if packet[5] == "1":
                ports["local_broadcast_ack"][port] += 1
            if key in pending or packet[5] != "1":
                port = None  # Ambiguous packet ID or no ACK requested.
            pending[key] = (tick, port)
            pending.move_to_end(key)
            if len(pending) > 512:
                pending.popitem(last=False)
    report = dict(events=dict(counts), **{k: dict(v) for k, v in ports.items()})
    if waits:
        waits.sort()
        report["probe_reply_queue_host_ms"] = dict(
            samples=len(waits), median_low=waits[(len(waits)-1)//2],
            p95=waits[(len(waits)*95-1)//100], maximum=waits[-1])
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path)
    reports = []
    for path in parser.parse_args().logs:
        with path.open(encoding="utf-8-sig", errors="replace") as stream:
            reports.append(analyze(stream))
    print(json.dumps(reports, indent=2))


if __name__ == "__main__":
    main()
