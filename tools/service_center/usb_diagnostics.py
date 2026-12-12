"""Live ESP32 USB logging and symbolization using the build's ELF."""
import codecs
import hashlib
from pathlib import Path
import re
import subprocess
import threading

from .device_service import _open_usb_service_port


def anonymous_summary(info, log):
    """Emit only known panel names, a numeric release and aggregate counts."""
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
    addresses = []
    for line in log.splitlines():
        if line.startswith("Backtrace:"):
            addresses.extend(re.findall(r"(0x[0-9a-fA-F]{8}):0x[0-9a-fA-F]{8}", line))
    addresses = list(dict.fromkeys(addresses))[:128]
    if not addresses:
        raise ValueError("В журнале нет строк Backtrace с адресами ESP32.")
    expected = set(re.findall(r"ELF file SHA256:\s*([0-9a-fA-F]{8,64})", log))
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
    return result.stdout.strip()
