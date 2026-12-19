"""Live ESP32 USB logging and symbolization using the build's ELF."""
import codecs
from collections import deque
import hashlib
from itertools import chain
from pathlib import Path
import re
import subprocess
import threading

from .device_service import _open_usb_service_port


# Keep the original text out of the report. Only fixed protocol tokens, a
# public build digest, an opaque 32-bit correlation hint and counters survive.
_EVENT = re.compile(
    r"(?:^|\s)(?:HZBOOT t=([0-9]{1,10}) ELF file SHA256: ([0-9a-f]{64})"
    r"|HZWP (tx|rx|ledger) t=([0-9]{1,10}) tag=([0-9a-f]{8}) "
    r"(?:type=([1-9]|10|11)(?: queued=([01]))?|result=([0-5]) reply=([01])))$"
)
_MILESTONE = re.compile(r"(?:^|\s)HZSTART (ui|link) ms=([0-9]{1,10})$")
_ARCHIVE = re.compile(r"(?:^|\s)HZSTART archive ms=([0-9]{1,10})$")
_REPLAY = re.compile(r"(?:^|\s)\[DeviceUI\] restoring ([0-9]{1,10}) messages completed in ([0-9]{1,10})ms\.$")
_KEY_REQUEST = re.compile(r"(?:^|\s)HZKEY request t=([0-9]{1,10}) queued=([01])$")
_SGR = re.compile(r"\x1b\[[0-9;]{0,20}m")


def _safe_events(log):
    for line in log.splitlines():
        clean = _SGR.sub("", line).rstrip()
        milestone = _MILESTONE.search(clean)
        if milestone and int(milestone[2]) <= 0xffffffff:
            yield f"HZSTART {milestone[1]} ms={int(milestone[2])}"
            continue
        archive = _ARCHIVE.search(clean)
        if archive and int(archive[1]) <= 0xffffffff:
            yield f"HZSTART archive ms={int(archive[1])}"
            continue
        replay = _REPLAY.search(clean)
        if replay and max(int(replay[1]), int(replay[2])) <= 0xffffffff:
            yield f"HZSTART replay records={int(replay[1])} ms={int(replay[2])}"
            continue
        key_request = _KEY_REQUEST.search(clean)
        if key_request and int(key_request[1]) <= 0xffffffff:
            yield f"HZKEY request t={int(key_request[1])} queued={key_request[2]}"
            continue
        match = _EVENT.search(clean)
        if not match:
            continue
        boot, digest, kind, tick, tag, frame, queued, result, reply = match.groups()
        if int(boot or tick) > 0xffffffff:
            continue
        if digest:
            yield f"HZBOOT t={int(boot)} ELF file SHA256: {digest}"
            continue
        prefix = f"HZWP {kind} t={int(tick)} tag={tag}"
        if kind == "ledger" and result is not None:
            yield f"{prefix} result={result} reply={reply}"
        elif kind == "tx" and queued is not None:
            yield f"{prefix} type={frame} queued={queued}"
        elif kind == "rx" and frame and queued is None:
            yield f"{prefix} type={frame}"


_FULL_PACKET = re.compile(r"TX queue is full, .*in favour of 0x([0-9a-fA-F]{8})$")
_QUEUE_STATUS = re.compile(
    r"\[DeviceUI\] radio TX queue unavailable/full: free=([0-9]{1,3}) max=([0-9]{1,3}) "
    r"result=(-?[0-9]{1,5}) packet=([0-9]{1,10})$"
)


def radio_counts(log):
    """Count independent observations. A Router warning and queue status may overlap."""
    # Correlate only recent queue warnings. Never export the mesh IDs.
    dropped = deque(maxlen=32)
    counts = dict(matched_full_32=0, tx=0, completed=0, busy_rx=0, busy_tx=0, retries=0, reliable_failed=0,
                  queue_full=0, accepted_full=0, rejected_32=0, other_result=0,
                  unhandled_256=0, airtime_fallback=0)
    markers = (("Started Tx (id=", "tx"), ("Completed sending (id=", "completed"),
               ("[RadioIf] Can not send yet, busyRx", "busy_rx"),
               ("[RadioIf] Can not send yet, busyTx", "busy_tx"),
               ("[Router] Send retransmission ", "retries"),
               ("[Router] Reliable send failed", "reliable_failed"),
               ("TX queue is full", "queue_full"),
               ("[DeviceUI] unhandled meshpacket portnum: 256", "unhandled_256"),
               ("from getTimeOnAir, use configured modem", "airtime_fallback"))
    for number, raw in enumerate(log.splitlines()):
        line = _SGR.sub("", raw).rstrip()
        if "HZBOOT " in line:
            dropped.clear()
        if "TX queue is full" in line:
            match = _FULL_PACKET.search(line)
            if match:
                dropped.append((number, int(match[1], 16)))
        status = _QUEUE_STATUS.search(line)
        if status:
            free, maximum, result, packet = map(int, status.groups())
            if not (free <= maximum <= 255 and packet <= 0xffffffff):
                continue
            if result == 32:
                counts["rejected_32"] += 1
                for event in reversed(dropped):
                    if packet and event[1] == packet and number - event[0] <= 128:
                        counts["matched_full_32"] += 1
                        dropped.remove(event)
                        break
            elif result == 0 and not free and maximum and packet:
                counts["accepted_full"] += 1
            else:
                counts["other_result"] += 1
            continue
        for marker, key in markers:
            if marker in line:
                counts[key] += 1
                break
    return counts


# Join only explicit packet IDs from the local trace. A queued DeviceUI
# event, another PRIVATE_APP payload or an adjacent line is not a match.
_PATH_LINE = re.compile(r"(?:DEBUG|INFO|WARN|ERROR)\s*\|\s*[0-9?:]{8} ([0-9]{1,10}) "
                        r"\[(PacketAPI|Router|RadioIf|DeviceUI)\] (.*)")
_MID = r"([a-fA-F0-9]{8})"
_TX = re.compile(r"HZTX packet=" + _MID + r" tag=([0-9a-f]{8}) type=([1-9]|10|11)")
_ADMIT = re.compile(r"HZQ packet=" + _MID + r" result=(-?[0-9]{1,5}) free=([0-9]{1,3}) max=([0-9]{1,3})")
_AIR = re.compile(r"(Started Tx|Completed sending) \(id=0x" + _MID + r" fr=0x[a-fA-F0-9]{8} .*")
_ACK = re.compile(r"Received a (ACK|NAK) for 0x" + _MID + r", stopping retransmissions")
_PATH = re.compile(r"HZPATH tag=([0-9a-f]{8}) type=([1-9]|10|11) "
                   r"event=(admit|full|reject32|other|start|end|ack|nak) elapsed_s=([0-9]{1,3})")


def wallet_paths(log):
    """Bounded, per-boot association. Export no mesh IDs, addresses or payloads."""
    pending = deque()
    by_id = {}
    previous = None
    for raw in log.splitlines():
        if len(raw) > 1024:
            continue
        line = _SGR.sub("", raw).strip()
        match = _PATH_LINE.fullmatch(line)
        if "HZBOOT " in line or line.startswith("ESP-ROM:"):
            pending.clear()
            by_id.clear()
        if not match:
            continue
        now, source, body = int(match[1]), match[2], match[3]
        if previous is not None and now < previous:
            pending.clear()
            by_id.clear()
        previous = now
        while pending and now - pending[0][0] > 600:
            del by_id[pending.popleft()[1]]
        if source == "PacketAPI":
            tx = _TX.fullmatch(body)
            if tx:
                mid = int(tx[1], 16)
                if not mid:
                    continue
                if mid in by_id:
                    by_id[mid] = None  # Ambiguous within this observation window.
                    continue
                if len(pending) >= 512:
                    del by_id[pending.popleft()[1]]
                pending.append((now, mid))
                by_id[mid] = (now, tx[2], tx[3])
                continue
            admission = _ADMIT.fullmatch(body)
            if not admission:
                continue
            mid = int(admission[1], 16)
            result, free, capacity = map(int, admission.groups()[1:])
            if not free <= capacity <= 255:
                continue
            event = "reject32" if result == 32 else "other" if result else "full" if capacity and not free else "admit"
        elif source == "RadioIf":
            air = _AIR.fullmatch(body)
            if not air:
                continue
            mid = int(air[2], 16)
            event = "start" if air[1] == "Started Tx" else "end"
        elif source == "Router":
            ack = _ACK.fullmatch(body)
            if not ack:
                continue
            mid, event = int(ack[2], 16), ack[1].lower()
        else:
            continue
        entry = by_id.get(mid)
        if entry:
            start, tag, frame = entry
            yield f"HZPATH tag={tag} type={frame} event={event} elapsed_s={now-start}"


_WAKE_START = re.compile(r"(?:^|\s)Horizon RGB backlight (wake|sleep) begin: brightness=([0-9]{1,3}) "
                         r"heap=([0-9]{1,10}) psram=([0-9]{1,10})$")
_WAKE_END = re.compile(r"(?:^|\s)Horizon RGB backlight (wake|sleep) end: ([0-9]{1,10}) ms$")


def backlight_summary(log):
    """Count complete and partial markers separately, including truncated logs."""
    groups = {}
    pending = None
    for raw in log.splitlines():
        line = _SGR.sub("", raw).strip()
        if line.startswith("ESP-ROM:") or "HZBOOT " in line:
            pending = None
        start = _WAKE_START.search(line)
        if start:
            brightness, heap, psram = map(int, start.groups()[1:])
            if brightness > 255 or max(heap, psram) > 0xffffffff:
                pending = None
                continue
            pending = start[1]
            stats = groups.setdefault(pending, dict(started=0, completed=0, min_heap=heap, min_psram=psram))
            stats["started"] += 1
            stats["min_heap"] = min(stats["min_heap"], heap)
            stats["min_psram"] = min(stats["min_psram"], psram)
        end = _WAKE_END.search(line)
        if end:
            if pending == end[1] and int(end[2]) <= 0xffffffff:
                stats = groups[pending]
                stats["completed"] += 1
                stats["max_ms"] = max(stats.get("max_ms", 0), int(end[2]))
            pending = None
    return groups


def anonymous_summary(info, log):
    """Export validated diagnostic fields without raw serial lines."""
    info = info or {}
    panel = {"35": "3,5″", "50": "5″"}.get(info.get("panel"), "нет данных")
    version = info.get("version")
    if not isinstance(version, str) or not re.fullmatch(r"[0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3}", version):
        version = "нет данных"
    rows = ["Сервисный Центр «Горизонт»", f"Последний опрос ПДА: {panel}, Horizon OS: {version}",
            "Число строк с признаками событий в открытом журнале:"]
    markers = (
        ("Сбой ядра", "guru meditation error"),
        ("Сторожевой таймер", "watchdog"),
        ("Просадка питания", "brownout"),
        ("Стек вызовов", "backtrace:"),
        ("Упоминания busyTx", "busytx"),
        ("Ошибка доставки", "reliable send failed"),
        ("Недостаточно места в LittleFS", "недостаточно места в littlefs"),
    )
    lines = log.casefold().splitlines()
    for title, marker in markers:
        rows.append(f"{title}: {sum(marker in line for line in lines)}")
    for phase, stats in backlight_summary(log).items():
        name = "Пробуждение" if phase == "wake" else "Сон"
        rows.append(f"{name} RGB · пар {stats['completed']} из {stats['started']}, "
                    f"максимум мс {stats.get('max_ms', 'нет данных')}, "
                    f"минимум heap {stats['min_heap']}, PSRAM {stats['min_psram']}")
        if stats['completed'] < stats['started']:
            rows.append("Есть начало без конца. Возможен обрыв журнала. Проверь исходную запись.")
    radio = radio_counts(log)
    if any(radio.values()):
        rows.append("Наблюдения радио могут пересекаться. Приём в очередь не подтверждает доставку.")
        rows.append("HZRADIO " + " ".join(f"{key}={value}" for key, value in radio.items()))
    events = list(_safe_events(log))
    if events:
        rows.append("События в порядке журнала. t — мс с запуска, tag — метка перевода.")
        rows.extend(events)
    paths = list(wallet_paths(log))
    if paths:
        rows.append("Время от PacketAPI в секундах. full означает приём с заполнением очереди, reject32 — отказ.")
        rows.extend(paths)
    return "\n".join(rows)


class UsbLogMonitor(threading.Thread):
    def __init__(self, port, emit, *, uart_service=False):
        super().__init__(daemon=True)
        self.port = port
        self.emit = emit
        self.uart_service = uart_service
        self.stopped = threading.Event()

    def run(self):
        disconnected = False
        while not self.stopped.is_set():
            decoder = codecs.getincrementaldecoder("utf-8")(errors="replace")
            try:
                with _open_usb_service_port(self.port) as link:
                    self.emit("usb_status", f"Чтение журнала · {self.port} · 115200")
                    disconnected = False
                    while not self.stopped.is_set():
                        if self.uart_service:
                            link.write(b"HZSC/1 LOG\n")
                            chunk = link.read_until(size=4096)
                            if chunk.startswith(b"HZSC/1 LOG "):
                                chunk = chunk[len(b"HZSC/1 LOG "):]
                        else:
                            chunk = link.read(4096)
                        text = decoder.decode(chunk)
                        if text:
                            self.emit("usb_log", text)
            except OSError as error:
                if not disconnected:
                    self.emit("usb_status", f"Ожидание {self.port} · {error}")
                    disconnected = True
                self.stopped.wait(0.5)
            finally:
                remaining = decoder.decode(b"", final=True)
                if remaining:
                    self.emit("usb_log", remaining)


def decode_backtraces(log, elf, addr2line):
    addresses = {}
    expected = set()
    fingerprints = set()
    unverified = partial = False
    in_trace = False
    for raw in chain(log.splitlines(), ("ESP-ROM:",)):
        line = _SGR.sub("", raw).strip()
        if line.startswith("ESP-ROM:") or "HZBOOT " in line:
            if in_trace:
                expected.update(fingerprints)
                unverified |= not fingerprints
                partial |= not any(len(item) == 64 for item in fingerprints)
            fingerprints.clear()
            in_trace = False
        if "ELF file SHA256:" in line:
            match = re.search(r"ELF file SHA256:[ \t]*([0-9a-fA-F]{8,64})(?:\.\.\.)?$", line)
            if not match:
                raise ValueError("Повреждена строка SHA256 ELF. Проверь исходный журнал.")
            fingerprints.add(match[1].lower())
        if line.startswith("Backtrace:"):
            for address in re.findall(r"(0x[0-9a-fA-F]{8}):0x[0-9a-fA-F]{8}\b", line):
                in_trace = True
                if len(addresses) < 128:
                    addresses.setdefault(address, None)
    addresses = list(addresses)
    if not addresses:
        raise ValueError("В журнале нет строк Backtrace с адресами ESP32.")
    if expected:
        with Path(elf).open("rb") as stream:
            digest = hashlib.sha256()
            for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(chunk)
            actual = digest.hexdigest()
        if not all(actual.startswith(prefix.lower()) for prefix in expected):
            raise ValueError("SHA256 ELF не совпадает с журналом. Выбери ELF именно этой прошивки.")
    result = subprocess.run(
        [addr2line, "-a", "-f", "-C", "-i", "-e", str(elf), *addresses],
        capture_output=True, text=True, errors="replace", timeout=10,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )
    if result.returncode:
        raise ValueError(result.stderr.strip() or "addr2line не обработал ELF.")
    warning = ""
    if unverified:
        warning = "Для части стеков нет SHA256 ELF в том же запуске. Совпадение сборки не подтверждено.\n"
    elif partial:
        warning = "Проверен только префикс SHA256 ELF. Для полной сверки нужен HZBOOT.\n"
    return warning + result.stdout.strip()
