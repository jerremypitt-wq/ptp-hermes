"""Live ESP32 USB logging and symbolization using the build's ELF."""
import errno
from datetime import datetime, timezone
import time
import tempfile
import shutil
from collections import Counter, deque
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
_CONTROL = re.compile(r"[\x00-\x1f\x7f-\x9f\u2028\u2029]")
_MAX_LINE = 8192


# Host reception time is independent from uptime on the PDA. Remove only our
# own prefix before matching strict protocol records or decoding a crash.
_STAMP = re.compile(r"^\[\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}Z\] ")
_SNAPSHOT = re.compile(
    r"HZSC/1 DIAG run=([0-9a-f]{8}) t=(\d{1,10}) panel=(35|50) version=(\d{1,3}\.\d{1,3}\.\d{1,3}) "
    r"reset=(\d{1,3}) screen=(\d{1,3}) gap=(\d{1,10}) radio=([01]) config=([01]) "
    r"heap=(\d{1,10}) min=(\d{1,10}) psram=(\d{1,10}) lost=(?P<lost>\d{1,10}) cut=(\d{1,10})", re.ASCII)
_ELF = re.compile(r"HZSC/1 ELF run=([0-9a-f]{8}) ELF file SHA256: ([0-9a-f]{64})")
_UPTIME = re.compile(r"HZSC/1 UPTIME run=([0-9a-f]{8}) seconds=(\d{1,10}) i2c=(\d{1,10}) "
                     r"failed=([01]) blocked=([01])", re.ASCII)
_ACTIVITY = re.compile(
    r"HZSC/1 IDLE run=([0-9a-f]{8}) t=(\d{1,10}) loops=(\d{1,10}) sleep=(\d{1,10}) touch=(\d{1,10}) "
    r"wake=(\d{1,10}) bat=(\d{1,10}) clock=(\d{1,10}) dir=(\d{1,10}) same=(\d{1,10}) presence=(\d{1,10})", re.ASCII)
_BATTERY = re.compile(
    r"HZSC/1 BAT run=([0-9a-f]{8}) state=([0-3]) session=(\d{1,10}) last=(\d{1,10}) "
    r"discharge=(\d{1,10}) pause=(\d{1,10}) unknown=(\d{1,10}) recovered=(\d{1,10}) "
    r"polls=(\d{1,10}) bad=(\d{1,10}) rate=(\d{1,10}) i2c=(\d{1,10}) gaps=(\d{1,10}) "
    r"flips=(\d{1,10}) reject=(\d{1,10}) soc=(\d{1,10}),(\d{1,10}),(\d{1,10}),(\d{1,10}) "
    r"save=(\d{1,10}) fail=(\d{1,10}) blocked=([01])", re.ASCII)
_SCREENS = (
    "Загрузка", "Перезапуск профиля", "Меню", "Чат", "Контакты", "Карточка контакта", "Открытые чаты",
    "Архив", "Досье", "Редактор досье", "Кошелёк", "Перевод", "Настройки кошелька", "Операция",
    "Настройки", "Каналы", "Канал", "Устройство", "Экран", "PIN", "Безопасность", "Сброс", "Об устройстве",
    "Время", "Звук", "Батарея", "Инструменты", "Мастер", "Детектор", "Выбор инструмента", "Сканирование",
    "Маршрут", "Статистика", "Журнал", "Карта", "Редактор точки", "Блокировка",
)
_CHANGE = re.compile(r"\bHZLEDGER t=\d{1,10} tag=[0-9a-f]{8} type=\d{1,2} ms=(\d{1,10}) change=(none|credit|debit)$")
_OPEN = re.compile(r"\bHZUI open t=(\d{1,10}) from=\d{1,3} to=(\d{1,3})$")
_TICK = re.compile(r"\bHZUI tick t=\d{1,10} screen=(\d{1,3}) elapsed=(\d{1,10})$")
_REJECT = re.compile(r"\bHZPROBE ignored t=\d{1,10} tag=[0-9a-f]{8} reason=(economy|mismatch|late|no_tx)$")
_SECRET = re.compile(r"(?i)\b(?:(?:master|user)?pin|password|passphrase|psk|(?:private|public|mesh)[ _-]?key|secret|token)\s*[:=]")


def clean_line(line):
    return _STAMP.sub("", _SGR.sub("", line)).strip()


def boot_boundary(line):
    return "HZBOOT " in line or line.startswith(("ESP-ROM:", "HZCAP connected ", "HZCAP run=", "HZCAP gap "))


def screen_label(value):
    index = int(value)
    return _SCREENS[index] if 0 <= index < len(_SCREENS) else "неизвестен"


def _diagnostic_snapshot(line):
    match = _SNAPSHOT.fullmatch(line)
    if match and all(int(match[i]) <= 0xffffffff for i in (2, 7, 10, 11, 12, 13, 14)):
        return match
    return None


def _runtime_snapshot(line, run):
    match = _UPTIME.fullmatch(line)
    if not match or match[1] != run:
        return None
    values = tuple(map(int, match.groups()[1:]))
    return values if max(values) <= 0xffffffff else None


def _activity_snapshot(line, run, tick):
    match = _ACTIVITY.fullmatch(line)
    if not match or match[1] != run or match[2] != tick:
        return None
    values = tuple(map(int, match.groups()[1:]))
    return values if max(values) <= 0xffffffff else None


def _activity_summary(first, last):
    delta = tuple((b - a) & 0xffffffff for a, b in zip(first, last))
    # Unsigned wrap is expected for long runs. Don't extrapolate short
    # captures to an hour or mix samples across boot/capture boundaries.
    interval = 0 < delta[0] < 0x80000000
    label = f"за {delta[0]} мс" if interval else "с запуска"
    _, loops, sleep, touch, wake, bat, clock, directory, same, presence = delta if interval else last
    return (f"Фоновая работа {label} · вызовов UI {loops} · со спящим экраном {sleep} · "
            f"опросов тача во сне {touch} · пробуждений экрана {wake} · опросов батареи {bat}\n"
            f"Сохранений часов {clock} · справочника {directory} · досье без изменений {same} · "
            f"объявлений кошелька принято в очередь {presence}")


def _battery_snapshot(line, run):
    match = _BATTERY.fullmatch(line)
    if not match or match[1] != run:
        return None
    values = tuple(map(int, match.groups()[1:]))
    return values if max(values) <= 0xffffffff else None


def _battery_summary(values):
    (state, session, last, discharge, pause, unknown, recovered, polls, bad, rate, i2c, gaps,
     flips, rejected, one, two, three, more, saves, failures, blocked) = values
    label = ("фаза не подтверждена", "USB-хост", "зарядка", "разряд")[state]
    warning = " · запись заблокирована" if blocked else ""
    return (f"Батарея · {label} · текущая сессия {session} с · предыдущая {last} с\n"
            f"С запуска устройства · разряд {discharge} с (включая плато {recovered} с) · "
            f"паузы и зарядка {pause} с · без подтверждения {unknown} с\n"
            f"Опросов {polls} · без достоверного замера {bad} · без скорости {rate} · "
            f"ошибок чтения I²C {i2c} · разрывов более 120 с {gaps}\n"
            f"Смен знака скорости {flips} · отклонено сигналов зарядки {rejected} · "
            f"изменений SOC через 1 / 2 / 3 / 4 и более опросов · {one} / {two} / {three} / {more}\n"
            f"Сохранений статистики {saves} · ошибок записи {failures}{warning}")


def diagnostic_overview(log):
    """Fixed labels and validated numbers only, safe for an anonymous export."""
    runs = {}
    batteries = {}
    runtimes = {}
    activities = {}
    active_run = activity_tick = first_activity = None
    totals = Counter()
    screens = Counter()
    times = Counter()
    rejects = Counter()
    for raw in log.splitlines():
        # Service frames are plain ASCII. Never turn decorated console text
        # into a snapshot by removing controls or whitespace.
        wire = _STAMP.sub("", raw)
        line = _SGR.sub("", wire).strip()
        if wire == "HZCAP console no_diag":
            totals["console"] += 1
            active_run = activity_tick = first_activity = None
            continue
        if boot_boundary(line):
            active_run = activity_tick = first_activity = None
        if wire.startswith("HZSC/1 IDLE "):
            sample = _activity_snapshot(wire, active_run, activity_tick)
            if sample:
                first_activity = first_activity or sample
                activities[active_run] = (first_activity, sample)
                activity_tick = None
            continue
        if wire.startswith("HZSC/1 UPTIME "):
            sample = _runtime_snapshot(wire, active_run)
            if sample:
                runtimes[active_run] = sample
            continue
        if wire.startswith("HZSC/1 BAT "):
            sample = _battery_snapshot(wire, active_run)
            if sample:
                batteries[active_run] = sample
            continue
        snap = _diagnostic_snapshot(wire)
        if snap:
            if snap[1] != active_run:
                first_activity = None
            run, tick, panel, version, reset, screen, gap, radio, cfg, heap, low, psram, lost, cut = snap.groups()
            active_run, activity_tick = run, tick
            if run not in runs:
                runs[run] = (int(lost), int(cut), "")
            first_lost, first_cut, _ = runs[run]
            status = (f"Запуск {run} · панель {panel} · версия {version} · {tick} мс · код сброса {reset}\n"
                      f"Экран «{screen_label(screen)}» · максимальный интервал UI {gap} мс · "
                      f"радио {'подключено' if radio=='1' else 'нет связи'} · "
                      f"настройки {'загружены' if cfg=='1' else 'ошибка загрузки'}\n"
                      f"Свободно в байтах · heap {heap} · минимум {low} · PSRAM {psram}\n"
                      f"UART с запуска · вытеснено {lost} · обрезано {cut} · "
                      f"после первого снимка +{max(0,int(lost)-first_lost)} / +{max(0,int(cut)-first_cut)}")
            runs[run] = (first_lost, first_cut, status)
        opened = _OPEN.search(line)
        if opened:
            screens[screen_label(opened[2])] += 1
        tick = _TICK.search(line)
        if tick:
            label = screen_label(tick[1])
            times[label] = max(times[label], int(tick[2]))
        change = _CHANGE.search(line)
        if change:
            totals[change[2]] += 1
            totals["duration"] = max(totals["duration"], int(change[1]))
        ignored = _REJECT.search(line)
        if ignored:
            rejects[ignored[1]] += 1
        for name, token in (("gaps","HZUI gap "), ("local","Got client heartbeat"),
                            ("phone","Send packet to phone"), ("timeout","HZPROBE timeout "),
                            ("drop","to make room in the TX queue"), ("merge","HZRAD coalesced "),
                            ("retire","HZRAD retired "), ("lost","HZCAP gap ")):
            if token in line:
                totals[name] += 1
    rows = ["ОБОЛОЧКА И ПАМЯТЬ"]
    for run, data in runs.items():
        rows.append(data[2])
        if run in runtimes:
            seconds, i2c, failed, blocked = runtimes[run]
            label = "Время с запуска, ошибка чтения" if blocked else "Общее время работы"
            warning = " · ошибка сохранения" if failed else ""
            rows.append(f"{label} {seconds // 3600}:{seconds // 60 % 60:02}:{seconds % 60:02} · "
                        f"ошибок чтения I²C {i2c}{warning}")
        elif run in batteries:
            rows.append(_battery_summary(batteries[run]))
        if run in activities:
            rows.append(_activity_summary(*activities[run]))
    if not runs:
        rows.append("Нет снимков состояния оболочки. "
                    "Для HZSC/1 DIAG проверь порт J2 на 3,5″ или USB-C на 5″ и версию прошивки.")
    if totals["console"]:
        rows.append(f"Чтение консоли без сервисных данных · периодов без ответа DIAG {totals['console']}")
    rows.append(f"Интервалы UI от 1 с · {totals['gaps']} · разрывы захвата · {totals['lost']}")
    for label, count in screens.items():
        rows.append(f"«{label}» · открытий {count} · до следующего вызова UI, максимум мс {times.get(label,'—')}")
    radio = radio_counts(log)
    rows.extend(["РАДИО И КОШЕЛЁК",
                 f"Стартов TX {radio['tx']} · завершений {radio['completed']} · повторов {radio['retries']} · "
                 f"локальных отказов {radio['reliable_failed']}",
                 f"Полная очередь {radio['queue_full']} · вытеснений {totals['drop']} · "
                 f"объединено повторов {totals['merge']} · снято с повтора {totals['retire']}",
                 f"Проверка получателя · истекло {totals['timeout']} · поздних ответов {rejects['late']} · "
                 f"без TX {rejects['no_tx']} · несовпадений {rejects['mismatch']+rejects['economy']}",
                 f"Изменений баланса по входящим пакетам · списаний {totals['debit']} · "
                 f"зачислений {totals['credit']} · обработка до {totals['duration']} мс",
                 f"Локальная активность · heartbeat {totals['local']} · пакетов клиенту {totals['phone']}",
                 "Счётчики относятся к полученным строкам. ACK не подтверждает проводку."])
    return "\n".join(rows)


class SessionLog:
    """Keep the entire current capture even after the Tk viewport rolls over."""
    def __init__(self):
        self.file = tempfile.SpooledTemporaryFile(max_size=512*1024, mode="w+t", encoding="utf-8", newline="")

    def append(self, text):
        self.file.write(text)

    def read(self):
        self.file.seek(0)
        return self.file.read()

    def tail(self):
        self.file.seek(0)
        return "".join(deque(self.file, maxlen=2500))

    def save(self, stream):
        self.file.seek(0)
        try:
            shutil.copyfileobj(self.file, stream)
        finally:
            self.file.seek(0, 2)

    def close(self):
        self.file.close()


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
        line = clean_line(raw)
        if boot_boundary(line):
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
        line = clean_line(raw)
        match = _PATH_LINE.fullmatch(line)
        if boot_boundary(line):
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
_WAKE_END = re.compile(r"(?:^|\s)Horizon RGB backlight (wake|sleep) (end|failed): ([0-9]{1,10}) ms$")


def backlight_summary(log):
    """Count complete and partial markers separately, including truncated logs."""
    groups = {}
    pending = None
    for raw in log.splitlines():
        line = clean_line(raw)
        if boot_boundary(line):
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
            if pending == end[1] and int(end[3]) <= 0xffffffff:
                stats = groups[pending]
                if end[2] == "failed":
                    stats["failed"] = stats.get("failed", 0) + 1
                else:
                    stats["completed"] += 1
                    stats["max_ms"] = max(stats.get("max_ms", 0), int(end[3]))
            pending = None
    return groups


def anonymous_summary(info, log):
    """Export validated diagnostic fields without raw serial lines."""
    info = info or {}
    panel = {"35": "3,5″", "50": "5″"}.get(info.get("panel"), "нет данных")
    version = info.get("version")
    if not isinstance(version, str) or not re.fullmatch(r"[0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3}", version):
        version = "нет данных"
    rows = ["Сервисный Центр «Горизонт»", diagnostic_overview(log), f"Последний опрос ПДА: {panel}, Horizon OS: {version}",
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
        failures = stats.get("failed", 0)
        if failures:
            rows.append(f"{name} RGB · команд подсветки без подтверждения — {failures}.")
        if stats['completed'] + failures < stats['started']:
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
    """One explicitly selected port per reader. Never search for a replacement."""
    def __init__(self, port, emit, *, uart_service=False):
        super().__init__(daemon=True)
        self.port = port
        self.emit = emit
        self.uart_hint = uart_service
        self.stopped = threading.Event()
        self._reset_service()

    def _reset_service(self):
        self.run_id = None
        self.activity_tick = None
        self.uart_lines = 0
        self.previous_lines = self.previous_lost = self.previous_cut = 0
        self.uart_service = False
        self.batch_logs = False

    def _snapshot(self, snap):
        # The bridge ID is a hint. A complete DIAG identifies the panel on this port.
        self.activity_tick = snap[2]
        self.uart_service = snap[3] == "50"
        self.batch_logs = self.uart_service and tuple(map(int, snap[4].split("."))) >= (2, 11, 23)
        lost, cut = int(snap["lost"]), int(snap[14])
        if self.run_id != snap[1]:
            self.run_id = snap[1]
            self.uart_lines = self.previous_lines = 0
            self.previous_lost, self.previous_cut = lost, cut
            self._record("HZCAP run=" + self.run_id)
        self.emit("usb_info", {"panel": snap[3], "version": snap[4]})
        if self.uart_service:
            delta = max(0, lost - self.previous_lost)
            status = f"{self.port} · 5″ USB-C / UART0 · строк получено {self.uart_lines}"
            if delta and self.uart_lines == self.previous_lines:
                status += " · есть снимки, но нет строк журнала"
            self.emit("usb_status", f"{status} · вытеснено за интервал +{delta} · обрезано +{max(0, cut - self.previous_cut)}")
            self.previous_cut = cut
            self.previous_lines, self.previous_lost = self.uart_lines, lost
        else:
            self.emit("usb_status", f"{self.port} · 3,5″ · сервисный порт J2 · DIAG получен")

    def _record(self, line):
        """Only an intact wire record may change the selected port's protocol."""
        snap = _diagnostic_snapshot(line)
        elf = _ELF.fullmatch(line)
        if snap:
            self._snapshot(snap)
        elif line.startswith("HZSC/1 IDLE "):
            if _activity_snapshot(line, self.run_id, self.activity_tick) is None:
                return
            self.activity_tick = None
        elif line.startswith("HZSC/1 UPTIME "):
            if _runtime_snapshot(line, self.run_id) is None:
                return
        elif line.startswith("HZSC/1 BAT "):
            if _battery_snapshot(line, self.run_id) is None:
                return
        elif elf:
            if self.run_id != elf[1]:
                return
        else:
            log_frame = self.run_id is not None and line.startswith("HZSC/1 LOG ")
            if log_frame:
                self.uart_lines += 1
                line = line[len("HZSC/1 LOG "):]
            # A control byte can either separate fields or interrupt a key.
            text = _SGR.sub("", line)
            line = _CONTROL.sub(" ", text)
            compact = _CONTROL.sub("", text).replace("\ufffd", "")
            if "HZSC/" in compact or _SECRET.search(line) or (compact != line and _SECRET.search(compact)):
                # Never copy a setup/profile exchange or a key into the trace.
                line = "[Скрыта служебная строка с настройками доступа]"
            elif not log_frame and (line.startswith("ESP-ROM:") or "HZBOOT " in line):
                self._reset_service()
            elif line.startswith("HZCAP gap "):
                self.activity_tick = None
        if line:
            stamp = datetime.now(timezone.utc).isoformat(timespec="milliseconds").replace("+00:00", "Z")
            self.emit("usb_log", f"[{stamp}] {line}\n")
        return snap is not None

    def _read_port(self, link):
        # Keep bytes up to LF so a read timeout inside UTF-8 or CRLF does not
        # break a console line. A paused service frame cannot be trusted.
        partial = b""
        paused = discard = False
        next_snapshot = 0
        self._reset_service()
        batch_until = 0
        diag_until = 0
        warned = False
        self._record("HZCAP connected port=" + self.port)
        self.emit("usb_status", f"Чтение журнала · {self.port} · 115200 · время получения UTC")
        try:
            while not self.stopped.is_set():
                now = time.monotonic()
                if diag_until and now >= diag_until:
                    diag_until = 0
                    paused = bool(partial)
                    self._reset_service()
                    if not warned:
                        self._record("HZCAP console no_diag")
                        self.emit("usb_status", f"{self.port} · нет ответа DIAG. Чтение консоли "
                                  "без сервисных данных. Для 3,5″ проверь USB J2, для 5″ — USB-C и версию прошивки.")
                        warned = True
                ready = now >= batch_until and (not self.uart_service or not partial or paused)
                if ready and now >= next_snapshot:
                    paused = bool(partial)
                    link.write(b"HZSC/1 DIAG\n")
                    next_snapshot = now + 10
                    diag_until = now + 2
                elif ready and self.uart_service and not diag_until and not link.in_waiting:
                    if self.batch_logs:
                        link.write(b"HZSC/1 LOG 4\n")
                        batch_until = now + 0.25
                    else:
                        link.write(b"HZSC/1 LOG\n")
                # The bridge VID only hints at read granularity. On a 3.5″
                # console it must never enable UART0 LOG requests.
                read_line = self.uart_service or (self.uart_hint and self.run_id is None)
                chunk = link.read_until(size=4096) if read_line else link.read(4096)
                if not chunk:
                    paused = bool(partial)
                    batch_until = 0
                    continue
                lines = (partial + chunk).split(b"\n")
                partial = lines.pop()
                for raw in lines:
                    if not discard and len(raw) > _MAX_LINE:
                        self._record("HZCAP gap oversized_line")
                    elif not discard and paused and raw.startswith(b"HZSC/"):
                        self._record("HZCAP gap partial_line")
                    elif not discard:
                        line = raw.removesuffix(b"\r").decode("utf-8", errors="replace")
                        if line == "HZSC/1 LOGEND":
                            batch_until = 0
                        elif self._record(line):
                            diag_until = 0
                            warned = False
                    paused = discard = False
                if len(partial) > _MAX_LINE:
                    if not discard:
                        self._record("HZCAP gap oversized_line")
                    discard = True
                    partial = b""
        finally:
            # Some console writers reset colour *after* the terminating LF.
            if not discard and _SGR.sub("", partial.decode("utf-8", errors="replace")):
                self._record("HZCAP gap partial_line")

    def run(self):
        # pySerial opens Windows COM handles exclusively. Access denied is
        # terminal: polling it could silently steal a different reader's port.
        disconnected = False
        try:
            while not self.stopped.is_set():
                try:
                    with _open_usb_service_port(self.port) as link:
                        disconnected = False
                        self._read_port(link)
                except OSError as error:
                    if (isinstance(error, PermissionError) or error.errno in (errno.EACCES, errno.EBUSY, errno.EPERM)
                            or getattr(error, "winerror", None) in (5, 32)
                            or any(token in str(error).lower() for token in ("permissionerror", "permission denied",
                                   "access is denied", "отказано в доступе", "exclusively lock"))):
                        self.emit("usb_status", f"{self.port} занят или доступ запрещён. Выбери другой порт.")
                        return
                    if not disconnected:
                        self._record("HZCAP gap disconnected")
                        self.emit("usb_status", f"Ожидание {self.port} · {error}")
                        disconnected = True
                    self.stopped.wait(0.5)
        except Exception as error:
            self.emit("usb_status", f"Ошибка чтения {self.port} · {error}")
        finally:
            self.emit("usb_done", self.port)


def decode_backtraces(log, elf, addr2line):
    addresses = {}
    expected = set()
    fingerprints = set()
    unverified = partial = False
    in_trace = False
    for raw in chain(log.splitlines(), ("ESP-ROM:",)):
        line = clean_line(raw)
        if boot_boundary(line):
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
