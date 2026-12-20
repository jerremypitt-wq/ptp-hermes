"""Shared background worker and event protocol for Service Center device operations.

Both firmware flashing and map deployment use the same stdout bridge, worker
lifecycle, exception reporting and GUI queue contract:
    ("log", text), ("stage", text), ("progress", value), ("done", ok, message)
"""
import hashlib
import re
import sys
import threading
import time
import traceback


class ServiceRejected(ValueError):
    """A device-originated refusal or an unconfirmed USB service operation."""


class QueueWriter:
    """File-like stdout/stderr sink that forwards text to the GUI queue."""

    def __init__(self, events):
        self.events = events

    def write(self, text):
        if text:
            self.events.put(("log", str(text)))
        return len(text or "")

    def flush(self):
        pass


def resolve_serial_port(choice, auto_value, list_ports, auto_pick, parse_vid):
    """Resolve the selected GUI port once for every device operation.

    Returns (device, vid, note). Raises ValueError before any worker is started
    when the selection is invalid or automatic discovery cannot find a port.
    """
    if choice == auto_value:
        ports, error = list_ports()
        if error:
            raise ValueError(error)
        port, note = auto_pick(ports)
        if not port:
            raise ValueError(
                "Не найдено COM-портов. Проверь USB-C платы, кабель с данными "
                "и драйвер USB-UART (CH340/CP210x), если он используется."
            )
        selected = next((item for item in (ports or []) if item.device == port), None)
        return port, selected.vid if selected is not None else None, note
    port = (choice or "").split(" ", 1)[0].strip()
    if not port:
        raise ValueError("Выбери COM-порт в главном окне.")
    return port, parse_vid(choice), ""


def enter_uart_download(port, expected_panel, *, probe=None, request=None):
    """Use a confirmed running firmware, or ask for an explicit manual ROM entry."""
    info = (probe or probe_device_info)(port, timeout=1.5)
    if not info:
        raise ValueError("ПДА не ответил по USB-C. Для пустой платы или старой прошивки войди через BOOT+RESET и выбери ручной режим.")
    if info["panel"] != expected_panel:
        raise ValueError("ПДА сообщил другую модель панели. Запись запрещена.")
    if not (request or request_rom_download)(port, expected=info):
        raise ValueError("ПДА не подтвердил переход в загрузчик через USB-C.")
    return info


class DeviceWorker(threading.Thread):
    """Common worker lifecycle for one exclusive device operation."""

    def __init__(self, events):
        super().__init__(daemon=True)
        self.events = events
        self.q = events

    def go(self):
        raise NotImplementedError("device worker must implement go()")

    def error_text(self, error):
        return str(error)

    def fail(self, message):
        self._result = (False, str(message))

    def run(self):
        old_out, old_err = sys.stdout, sys.stderr
        result = None
        self._result = None
        sys.stdout = sys.stderr = QueueWriter(self.events)
        try:
            result = self.go()
        except ServiceRejected as error:
            result = (False, self.error_text(error))
        except Exception as error:  # noqa: BLE001 - all operation failures reach the UI
            self.events.put(("log", traceback.format_exc()))
            result = (False, self.error_text(error))
        finally:
            sys.stdout, sys.stderr = old_out, old_err
        # Completion is queued only after stdout/stderr are restored, so the
        # UI cannot start another device operation while this worker owns them.
        result = result if result is not None else self._result
        if result is not None:
            ok, message = result
            self.events.put(("done", bool(ok), str(message)))



def _open_usb_service_port(port):
    """Open the Horizon service on native USB or UART0 without a bootloader reset."""
    import serial

    link = serial.Serial()
    link.port = port
    link.baudrate = 115200
    link.timeout = 0.12
    link.write_timeout = 1.0
    link.dsrdtr = False
    link.rtscts = False
    link.dtr = False
    link.rts = False
    if sys.platform != "win32":
        link.exclusive = True
    link.open()
    return link


def _read_device_info(link, timeout):
    link.write(b"HZSC/1 INFO\n")
    link.flush()
    deadline = time.monotonic() + max(0.2, float(timeout))
    while time.monotonic() < deadline:
        raw = link.readline()
        if not raw.startswith(b"HZSC/1 INFO "):
            continue
        if not raw.endswith(b"\n"):
            return None
        try:
            line = raw.decode("ascii")
        except UnicodeDecodeError:
            return None
        fields = {}
        for item in line[len("HZSC/1 INFO "):].split():
            if "=" in item:
                key, value = item.split("=", 1)
                if key in fields:
                    return None
                fields[key] = value
        public_key = fields.pop("mesh_key", "")
        fields.pop("fingerprint", None)
        if re.fullmatch(r"[a-fA-F0-9]{64}", public_key) and int(public_key, 16):
            fields["fingerprint"] = hashlib.sha256(bytes.fromhex(public_key)).hexdigest()
        if fields.get("panel") in {"35", "50"} and fields.get("version"):
            return fields
        return None
    return None


def _verify_connected_device(link, expected, timeout):
    if expected is None:
        return
    actual = _read_device_info(link, timeout)
    if not actual:
        raise ServiceRejected("Подтверждённый ПДА перестал отвечать. Подключи его и повтори операцию.")
    keys = ("panel", "version", "fingerprint" if expected.get("fingerprint") else "node")
    if any(expected.get(key) and actual.get(key) != expected[key] for key in keys):
        raise ServiceRejected("На выбранном порту ответил другой ПДА. Выбери нужное устройство заново.")


def probe_device_info(port, timeout=1.5):
    """Read the running firmware's identity from the chosen USB port."""
    link = _open_usb_service_port(port)
    try:
        link.reset_input_buffer()
        return _read_device_info(link, timeout)
    finally:
        link.close()


def probe_restarted_device(port, panel, expected=None, *, probe=None):
    """Retry the selected port while Windows re-enumerates USB after reset."""
    for attempt in range(4):
        try:
            info = (probe or probe_device_info)(port, timeout=0.8)
        except OSError as error:
            print(f"Проверка USB после записи, попытка {attempt + 1}: {error}")
            info = None
        if info:
            key = "fingerprint" if expected and expected.get("fingerprint") else "node"
            if ((panel and info["panel"] != panel) or
                    (expected and expected.get(key) and info.get(key) != expected[key])):
                raise ValueError("На выбранном порту ответил другой ПДА.")
            return info
        if attempt < 3:
            time.sleep(0.35)
    return None


def verify_running_version(info, target):
    if not info:
        raise ServiceRejected("Запуск не подтверждён. Проверь USB и версию в «Обзоре» до повтора.")
    if info.get("version") != target:
        raise ServiceRejected(f"ПДА сообщил версию {info.get('version')}, ожидалась {target}. "
                              "Обновление не подтверждено. Сохрани журнал и проверь устройство.")


def request_rom_download(port, timeout=2.5, *, expected=None, keep_open=False):
    """Ask the confirmed device to enter ESP32-S3 ROM download mode."""

    link = _open_usb_service_port(port)
    try:
        link.reset_input_buffer()
        _verify_connected_device(link, expected, timeout)
        link.write(b"HZSC/1 BOOT\n")
        link.flush()
        deadline = time.monotonic() + max(0.5, float(timeout))
        while time.monotonic() < deadline:
            line = link.readline().strip()
            if line == b"HZSC/1 READY":
                # Firmware flushes the acknowledgement before a 120 ms restart delay.
                time.sleep(0.25)
                if keep_open:
                    # Transfer ownership only on READY. The caller must confirm ROM
                    # on this very handle, and close it even when sync fails.
                    retained, link = link, None
                    return retained
                return True
        return False
    finally:
        if link is not None:
            link.close()



def apply_rank_permissions(port, masks, timeout=25.0):
    """Persist the four rank permission masks through the running USB service."""
    import time

    values = tuple(masks)
    if len(values) != 4 or any(type(value) is not int or not 0 <= value <= 15 for value in values):
        raise ValueError("Для игровых прав нужны четыре маски 0..15")
    command = ("HZSC/1 RIGHTS " + ",".join(str(value) for value in values)).encode("ascii") + bytes([10])
    deadline = time.monotonic() + max(1.0, float(timeout))
    while time.monotonic() < deadline:
        link = None
        try:
            link = _open_usb_service_port(port)
            link.reset_input_buffer()
            link.write(command)
            link.flush()
            response_deadline = min(deadline, time.monotonic() + 1.0)
            while time.monotonic() < response_deadline:
                line = link.readline().strip()
                if line == b"HZSC/1 RIGHTS OK":
                    return True
                if line.startswith(b"HZSC/1 RIGHTS "):
                    return False  # Explicit rejection. Do not retry flash writes.
        except Exception:  # USB device may be rebooting/re-enumerating
            pass
        finally:
            if link is not None:
                try:
                    link.close()
                except Exception:
                    pass
        time.sleep(0.35)
    return False


def apply_wallet_enabled(port, enabled, timeout=15.0, *, currency_label=None):
    """Apply wallet display settings over USB."""
    import time
    from .horizon_profiles import validate_wallet_currency

    command = b"HZSC/1 WALLET " + (b"1" if enabled else b"0")
    if currency_label is not None:
        command += b" " + validate_wallet_currency(currency_label).encode("utf-8")
    command += b"\n"
    deadline = time.monotonic() + max(1.0, float(timeout))
    while time.monotonic() < deadline:
        link = None
        try:
            link = _open_usb_service_port(port)
            link.reset_input_buffer()
            link.write(command); link.flush()
            response_deadline = min(deadline, time.monotonic() + 1.0)
            while time.monotonic() < response_deadline:
                line = link.readline().strip()
                if line == b"HZSC/1 WALLET OK": return True
                if line.startswith(b"HZSC/1 WALLET "): return False
        except Exception:
            pass
        finally:
            if link is not None:
                try: link.close()
                except Exception: pass
        time.sleep(0.25)
    return False


def _send_service_frames(port, frames, reply_group, timeout, *, expected=None):
    prefix = f"HZSC/1 {reply_group} ".encode("ascii")
    link = _open_usb_service_port(port)
    try:
        link.reset_input_buffer()
        _verify_connected_device(link, expected, timeout)
        for index, frame in enumerate(frames):
            link.write(frame)
            link.flush()
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                response = link.readline().strip()
                if not response.startswith(prefix):
                    continue
                status = response[len(prefix):]
                if status == b"OK":
                    break
                if index == len(frames) - 1 and status.startswith(b"OK RESTART "):
                    seconds = status[len(b"OK RESTART "):]
                    if seconds.isdigit() and 1 <= int(seconds) <= 30:
                        return int(seconds)
                reason = status.decode("ascii", errors="replace")
                details = {
                    "SAVE_ERROR": "ПДА не подтвердил запись настроек (SAVE_ERROR). Проверь хранилище перед повтором.",
                    "CATALOG_MISMATCH": "Ранг или группировка отсутствует в профиле ПДА.",
                    "USE_DEVICE": "Баланс изменяется через раздел «Устройство».",
                    "RADIO_NOT_READY": "Каналы радио ещё не загружены на ПДА.",
                    "RADIO_REJECTED": "Радиомодуль отклонил запись канала.",
                    "RADIO_UNCONFIRMED": "ПДА не подтвердил сохранение всех каналов. Проверь их перед повторной записью.",
                    "WALLET_BUSY": "На ПДА есть незавершённый перевод. Дождись его завершения.",
                    "WALLET_NO_ID": "Радиомодуль ещё не сообщил идентификатор ПДА. Дождись запуска и повтори.",
                    "WALLET_OWNER_MISMATCH": "Принадлежность кошелька этому ПДА не подтверждена. Сохрани данные и журнал диагностики для проверки техником. Без суммы можно применить данные персонажа.",
                    "WALLET_STORAGE_ERROR": "ПДА не подтвердил доступ к хранилищу кошелька. Сохрани данные и открой «Диагностику» для проверки ошибки.",
                    "WALLET_UNAVAILABLE": "Кошелёк на ПДА недоступен. Проверь сообщение на его экране. Без суммы можно применить данные персонажа.",
                    "RECOVERY_PENDING": "ПДА ещё завершает предыдущую запись баланса.",
                }
                raise ServiceRejected(details.get(reason, f"ПДА отклонил операцию ({reason})."))
            else:
                raise ServiceRejected("ПДА не подтвердил операцию. Проверь USB и версию прошивки.")
        return 0
    finally:
        link.close()


def apply_profile_settings(port, masks, enabled, currency_label, timeout=8.0, *, bundle=None, expected=None, currency_forms=None):
    """Apply the portable profile without changing character, channels or funds."""
    from .horizon_profiles import currency_wire

    values = tuple(masks)
    if len(values) != 4 or any(type(value) is not int or not 0 <= value <= 15 for value in values):
        raise ValueError("Для игровых прав нужны четыре маски 0..15")
    currency = currency_wire(currency_label, currency_forms).encode("utf-8")
    fields = ",".join(map(str, values))
    settings = f"{fields} {int(enabled)} ".encode("ascii") + currency + b"\n"
    if bundle is None:
        return _send_service_frames(port, [b"HZSC/1 PROFILE " + settings], "PROFILE", timeout, expected=expected)

    from .profile_bundle import MAX_BUNDLE_BYTES, bundle_crc32

    if not isinstance(bundle, bytes) or not 11 <= len(bundle) <= MAX_BUNDLE_BYTES:
        raise ValueError("Недопустимый размер профиля HZDP")
    frames = [f"HZSC/1 HZDP_BEGIN {len(bundle)} {bundle_crc32(bundle):08x}\n".encode("ascii")]
    for offset in range(0, len(bundle), 100):
        chunk = bundle[offset:offset + 100].hex()
        frames.append(f"HZSC/1 HZDP_CHUNK {offset} {chunk}\n".encode("ascii"))
    frames.append(b"HZSC/1 HZDP_COMMIT 0 " + settings)
    return _send_service_frames(port, frames, "PROFILE", timeout, expected=expected)


def _device_text(text, label, *, allow_empty=False):
    if not isinstance(text, str) or any(ord(char) < 32 or ord(char) == 127 for char in text):
        raise ValueError(f"{label} содержит недопустимые символы.")
    encoded = text.encode("utf-8")
    if len(encoded) > 39 or (not allow_empty and not encoded):
        raise ValueError(f"{label}: допустимо до 39 байт UTF-8.")
    return encoded.hex() or "-"


CHANNEL_KEYS = ("Без ключа", "Default", *(f"Simple{i}" for i in range(1, 11)),
                "Не менять (текущий)")


def device_configuration_command(callsign, name, rank_id, group_id, channels, *, balance=None, operation_id=None, radio=None):
    """Serialize a confirmed character setup for the currently installed catalog."""
    import re

    if any(not isinstance(key, str) or not re.fullmatch(r"[a-z0-9][a-z0-9._-]{0,62}", key)
           for key in (rank_id, group_id)):
        raise ValueError("Выбери ранг и группировку.")
    if len(channels) != 3 or any(type(channel) is not int or not 0 <= channel <= 7 for channel in channels):
        raise ValueError("Номера каналов должны быть в диапазоне 0–7.")
    if balance is None:
        token = amount = "-"
    else:
        if type(balance) is not int or not 0 <= balance <= (1 << 63) - 1:
            raise ValueError("Недопустимый баланс.")
        if not isinstance(operation_id, str) or not re.fullmatch(r"[0-9a-f]{32}", operation_id):
            raise ValueError("Недопустимый идентификатор операции.")
        token, amount = operation_id, str(balance)
    call = _device_text(callsign, "Позывной")
    character = _device_text(name, "Имя персонажа", allow_empty=True)
    mapping = ",".join(map(str, channels))
    fields = [rank_id, group_id, mapping, call, character, token, amount]
    if radio is not None:
        if len(set(channels)) != 3 or 0 in channels[1:]:
            raise ValueError("Выбери разные каналы. Канал 0 доступен только для общего чата.")
        if len(radio) != 3:
            raise ValueError("Нужны настройки трёх радиоканалов.")
        for name, key in radio:
            encoded = _device_text(name, "Имя канала", allow_empty=True)
            if encoded != "-" and len(encoded) > 22:
                raise ValueError("Имя канала в эфире должно занимать до 11 байт UTF-8.")
            if key is not None and (type(key) is not int or not 0 <= key <= 11):
                raise ValueError("Выбери ключ канала.")
            fields.append(f"{'-' if key is None else key}:{encoded}")
    return ("HZSC/1 DEVICE_COMMIT " + " ".join(fields) + "\n").encode("ascii")


def read_device_configuration(port, expected, timeout=2.0):
    """Read the selected PDA's settings on the same connection used for identification."""
    prefix = b"HZSC/1 DEVICE_DATA "
    link = _open_usb_service_port(port)
    try:
        link.reset_input_buffer()
        _verify_connected_device(link, expected, timeout)
        link.write(b"HZSC/1 DEVICE_READ\n")
        link.flush()
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            response = link.readline().strip()
            if not response.startswith(prefix):
                continue
            try:
                rank, group, mapping, callsign, name, balance = response[len(prefix):].decode("ascii").split()
                if any(key != "-" and not re.fullmatch(r"[a-z0-9][a-z0-9._-]{0,62}", key)
                       for key in (rank, group)):
                    raise ValueError("invalid catalog ID")
                if not re.fullmatch(r"[0-7],[0-7],[0-7]", mapping):
                    raise ValueError("invalid channels")
                if balance != "-" and (not re.fullmatch(r"[0-9]{1,19}", balance) or int(balance) > (1 << 63) - 1):
                    raise ValueError("invalid balance")
                texts = []
                for token in (callsign, name):
                    value = "" if token == "-" else bytes.fromhex(token).decode("utf-8")
                    if _device_text(value, "", allow_empty=True) != token:
                        raise ValueError("invalid device text")
                    texts.append(value)
            except ValueError as error:
                raise ServiceRejected("ПДА вернул некорректные данные устройства.") from error
            return {"rank": rank, "group": group, "channels": tuple(mapping.split(",")),
                    "callsign": texts[0], "name": texts[1], "balance": None if balance == "-" else int(balance)}
    finally:
        link.close()
    raise ServiceRejected("ПДА не вернул данные устройства. Проверь подключение и версию прошивки.")


def apply_device_configuration(port, command, timeout=8.0, *, expected=None):
    return _send_service_frames(port, [command], "DEVICE", timeout, expected=expected)
