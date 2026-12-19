#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""HorizonFlasher - полевая прошивка ПДА «Горизонт» (ESP32-S3) без VSCode и интернета.

В поле рядом с программой лежит папка пакета прошивки (flash.json + .bin,
готовится дома через make_package.py), плата подключена к своему USB-разъёму прошивки кабелем с данными.
Запуск - дальше всё само: порт определяется автоматически, прошивка льётся
по манифесту. Сборка одного .exe для поля: build_exe.bat.
"""
import re
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import PurePosixPath, PureWindowsPath
import sys
import tempfile
import time

from partition_table import BLOCK, find_data_partition, read_partition_table

APP = "HorizonFlasher"
MANIFEST = "flash.json"
# Диагонали, под которые собираются разные образы (см. tools/build/build.py).
# Образ 3.5" (SPI-панель) не работает на 5"/7" (RGB) и наоборот, поэтому
# диагональ пишется в манифест и показывается до прошивки, а не выясняется
# «почему-то чёрный экран» уже после.
PANEL_NAMES = {
    "35": '3.5" (480x320)',
    "50": '5.0" (800x480)',
    "70": '7.0" (800x480)',
}


def panel_label(m):
    """Строка «под какую плату» для логов и GUI."""
    p = str(m.get("panel") or "")
    if not p:
        return "не указана (пакет старого образца)"
    return PANEL_NAMES.get(p, p)

VID_CH340 = 0x1A86  # USB-UART (в т.ч. CH340K на Advance 5") — поддерживает запись
VID_CP210X = 0x10C4
VID_ESP_JTAG = 0x303A  # встроенный USB ESP32-S3; не обязательный VID платы
# VID — эвристика выбора, а не доказательство модели платы/разъёма.
VID_USB_UART = (VID_CH340, VID_CP210X)
VID_PREFERRED = (VID_ESP_JTAG, *VID_USB_UART)
HINT_USB = ("подсказка: USB-UART CH340/CP210x и встроенный USB ESP32-S3 поддерживают прошивку; "
            "на Advance 5\" используется USB-C платы, порт CH340 допустим")
PREFLIGHT_BAUD = 115200  # маленькую таблицу читаем надёжно, независимо от write baud
CONNECT_PATTERNS = ("failed to connect", "no serial data received",
                    "timed out waiting for packet")
BUSY_PATTERNS = ("could not open port", "access is denied", "permission denied")
HINT_DANCE = ("плата не в режиме прошивки: зажми BOOT, коротко нажми RST, "
              "держи BOOT и снова жми ПРОШИТЬ (USB-кабель должен передавать данные). ")
HINT_BUSY = ("порт занят другой программой: закрой монитор порта "
             "(ESP Decoder, PuTTY, монитор VSCode) и жми ПРОШИТЬ снова. ")


def fail_text(lead, code, err, buttonless=False):
    """Diagnose esptool failures; never tell an already provisioned J2 device to press buttons."""
    reason = err.rstrip(". ") if err else f"esptool код {code}"
    msg = f"{lead}: {reason}. "
    low = (err or "").lower()
    if any(p in low for p in CONNECT_PATTERNS):
        if buttonless:
            msg += ("ПДА подтвердил переход в загрузчик. Проверь кабель, порт и соединение. ")
        else:
            msg += HINT_DANCE
    elif any(p in low for p in BUSY_PATTERNS):
        msg += HINT_BUSY
    msg += "Подсказки: другой кабель/порт USB, скорость 115200 (для проверки связи)."
    return msg


def preferred_first(ports):
    """Приоритетные VID — первыми, в порядке VID_PREFERRED (остальные — как были)."""
    def key(p):
        vid = p.vid or 0
        return VID_PREFERRED.index(vid) if vid in VID_PREFERRED else len(VID_PREFERRED)
    return sorted(ports, key=key)


def win_console_utf8():
    if os.name != "nt":
        return
    try:
        import ctypes

        ctypes.windll.kernel32.SetConsoleOutputCP(65001)
    except Exception:
        pass
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass


def base_dir():
    # Рядом с .exe (PyInstaller) или рядом со скриптом.
    if getattr(sys, "frozen", False):
        return os.path.dirname(os.path.abspath(sys.executable))
    return os.path.dirname(os.path.abspath(__file__))


def find_package(arg):
    if arg:
        d = os.path.abspath(arg)
        if not os.path.isdir(d):
            return None, f"папка пакета не найдена: {arg}"
        return d, None
    root = base_dir()
    cands = []
    fw = os.path.join(root, "firmware")
    if os.path.isfile(os.path.join(fw, MANIFEST)):
        cands.append(fw)
    try:
        names = sorted(os.listdir(root))
    except OSError:
        names = []
    for name in names:
        p = os.path.join(root, name)
        if name != "firmware" and os.path.isdir(p) and os.path.isfile(os.path.join(p, MANIFEST)):
            cands.append(p)
    if len(cands) == 1:
        return cands[0], None
    if not cands:
        return None, f"пакет прошивки не найден (рядом с программой нет папки с {MANIFEST})"
    return None, "найдено несколько пакетов - укажи один ключом --package:\n  " + "\n  ".join(cands)


def _inside_package(root, path):
    try:
        return os.path.normcase(os.path.commonpath((root, os.path.realpath(path)))) == os.path.normcase(root)
    except ValueError:  # разные диски на Windows
        return False


def _package_file(root, name):
    if not isinstance(name, str) or not name or "\\" in name:
        raise ValueError("неверное имя файла")
    posix, windows = PurePosixPath(name), PureWindowsPath(name)
    if (posix.is_absolute() or windows.is_absolute() or windows.drive or ".." in posix.parts or
            any(ord(c) < 32 or ord(c) == 127 or c in '<>:"|?*' for c in name)):
        raise ValueError(f"опасный путь: {name}")
    path = os.path.realpath(os.path.join(root, *posix.parts))
    if not _inside_package(root, path):
        raise ValueError(f"путь за пределами пакета: {name}")
    if not os.path.isfile(path):
        raise ValueError(f"нет файла '{name}'")
    return path


def _validate_parts_against_table(parts, entries, fs):
    """Reject writes into data partitions except the explicitly tagged FS/OTA image."""
    fs_offset, fs_size, _label = fs
    for p in parts:
        offset, size, tag = p["offset"], os.path.getsize(p["file"]), p["tag"]
        end = (offset + size + BLOCK - 1) // BLOCK * BLOCK  # esptool erases whole sectors
        if tag == "fs" and (offset != fs_offset or size != fs_size):
            raise ValueError("образ ФС должен точно совпадать с разделом в таблице")
        for data_off, data_size, label, typ, subtype, _flags in entries:
            if typ == 0 or end <= data_off or offset >= data_off + data_size:
                continue
            allowed_fs = tag == "fs" and data_off == fs_offset and offset == data_off and end <= data_off + data_size
            # boot_app0.bin intentionally sets the OTA selection; unlike NVS or
            # LittleFS this metadata is part of the standard firmware package.
            allowed_ota = (tag == "" and typ == 1 and subtype == 0 and
                           os.path.basename(p["file"]).lower() == "boot_app0.bin" and
                           offset == data_off and end <= data_off + data_size)
            if not (allowed_fs or allowed_ota):
                raise ValueError(f"образ {os.path.basename(p['file'])} затрагивает раздел данных '{label}'")


def validate_firmware_layout(m):
    """Validate package paths, erase ranges and its ESP partition table.

    Re-run immediately before erasing/writing, since a CLI package directory
    can change after the manifest was first opened. This is not a signature
    check and cannot prevent concurrent modification by another process.
    """
    root = m.get("_pkgdir")
    parts = m.get("parts")
    if m.get("chip") != "esp32s3" or not isinstance(root, str) or not isinstance(parts, list) or not 1 <= len(parts) <= 32:
        raise ValueError("неверный чип или список частей прошивки")
    spans = []
    expected_images = {
        "bootloader.bin": (0x0000, ""),
        "partitions.bin": (0x8000, ""),
        "boot_app0.bin": (0xE000, ""),
        "firmware.bin": (0x10000, ""),
        "littlefs.bin": (None, "fs"),
    }
    for p in parts:
        if (not isinstance(p, dict) or type(p.get("offset")) is not int or
                not isinstance(p.get("file"), str) or p.get("tag") not in ("", "fs") or
                not _inside_package(root, p["file"]) or not os.path.isfile(p["file"])):
            raise ValueError("неверная часть или путь файла прошивки")
        name = os.path.basename(p["file"]).lower()
        if name not in expected_images:
            raise ValueError(f"неподдерживаемый образ в пакете: {name}")
        expected_offset, expected_tag = expected_images[name]
        if p["tag"] != expected_tag or (expected_offset is not None and p["offset"] != expected_offset):
            raise ValueError(f"неверный адрес или тег образа {name}")
        offset, size = p["offset"], os.path.getsize(p["file"])
        end = (offset + size + BLOCK - 1) // BLOCK * BLOCK
        if offset < 0 or offset % BLOCK or not size or end > 0x1000000:
            raise ValueError(f"неверные границы образа {os.path.basename(p['file'])}")
        spans.append((offset, end))
    spans.sort()
    if any(a[1] > b[0] for a, b in zip(spans, spans[1:])):
        raise ValueError("образы или стираемые секторы пересекаются")
    tables = [p for p in parts if p["offset"] == 0x8000 and p["tag"] == ""]
    if len(tables) != 1 or os.path.getsize(tables[0]["file"]) > BLOCK:
        raise ValueError("нужна таблица разделов по адресу 0x8000")
    entries = read_partition_table(tables[0]["file"])
    if any(offset + size > 0x1000000 for offset, size, *_ in entries):
        raise ValueError("раздел выходит за границы flash 16 МБ")
    fs = find_data_partition(entries)
    if sum(p["tag"] == "fs" for p in parts) > 1:
        raise ValueError("несколько образов ФС")
    _validate_parts_against_table(parts, entries, fs)
    return entries, fs


def load_manifest(pkgdir):
    root = os.path.realpath(pkgdir)
    path = os.path.join(root, MANIFEST)
    try:
        with open(path, encoding="utf-8") as f:
            m = json.load(f)
    except FileNotFoundError:
        return None, f"в пакете нет {MANIFEST}"
    except (OSError, UnicodeError, json.JSONDecodeError) as e:
        return None, f"{MANIFEST} не читается: {e}"
    if not isinstance(m, dict):
        return None, f"{MANIFEST}: корень должен быть объектом"
    if m.get("kind") not in (None, "firmware"):
        return None, f"{MANIFEST}: неверный тип пакета прошивки"
    baud = m.get("baud", 921600)
    if isinstance(baud, str) and len(baud) <= 10 and baud.isascii() and baud.isdigit():
        baud = int(baud)
    if type(baud) is not int or baud <= 0:
        return None, f"{MANIFEST}: неверная скорость"
    m["baud"] = baud
    if not isinstance(m.get("parts"), list) or not 1 <= len(m["parts"]) <= 32:
        return None, f"{MANIFEST}: неверный список частей"
    parts = []
    for i, p in enumerate(m["parts"]):
        if not isinstance(p, dict):
            return None, f"{MANIFEST}: часть #{i} - не объект"
        try:
            off = int(str(p["offset"]), 0)
            fp = _package_file(root, p.get("file"))
            tag = p.get("tag", "")
            if tag not in ("", "fs"):
                raise ValueError("неизвестный тег")
        except (KeyError, ValueError, TypeError, OSError) as e:
            return None, f"{MANIFEST}: часть #{i}: {e}"
        parts.append({"offset": off, "file": fp, "tag": tag})
    m["parts"] = parts
    m["_pkgdir"] = root  # внутренняя метка, не берётся из JSON
    try:
        validate_firmware_layout(m)
    except (OSError, ValueError) as e:
        return None, f"{MANIFEST}: {e}"
    return m, None


def list_serial_ports():
    try:
        from serial.tools import list_ports
    except ImportError:
        return None, "нет модуля pyserial (дома: pip install -r requirements.txt)"
    try:
        ports = sorted(list_ports.comports(), key=lambda p: p.device or "")
    except Exception as e:
        return None, f"не могу перечислить порты: {e}"
    return ports, None


def describe(p):
    s = getattr(p, "device", None) or "?"
    vid = getattr(p, "vid", None)
    if vid is not None:
        pid = getattr(p, "pid", None) or 0
        s += f" [{vid:04X}:{pid:04X}]"
    description = getattr(p, "description", None)
    if description:
        s += f" {description}"
    return s


def pick_port(cli_port):
    if cli_port:
        return cli_port, None
    ports, err = list_serial_ports()
    if err:
        return None, err
    ports = [p for p in ports if p.device]
    if not ports:
        return None, (
            "не найдено COM-портов. Проверь USB-C платы, кабель с данными "
            "(не charge-only) и драйвер USB-UART, если используется CH340/CP210x."
        )
    pref = [p for p in ports if (p.vid or 0) in VID_PREFERRED]
    cands = preferred_first(pref) or ports
    if len(cands) == 1:
        print(f"Порт определён автоматически: {describe(cands[0])}")
        if (cands[0].vid or 0) != VID_ESP_JTAG:
            print(HINT_USB)
        return cands[0].device, None
    print("Найдено несколько портов:")
    for i, p in enumerate(cands, 1):
        mark = "  <-- похож на программатор" if (p.vid or 0) in VID_PREFERRED else ""
        print(f"  {i}. {describe(p)}{mark}")
    try:
        n = int(input("Номер порта платы: ").strip())
        return cands[n - 1].device, None
    except (ValueError, IndexError, EOFError, KeyboardInterrupt):
        return None, "порт не выбран"


class _Tee:
    """Прозрачный тройник: пишет дальше в поток и копит копию для диагноза."""

    def __init__(self, stream):
        self.stream = stream
        self.buf = []

    def write(self, s):
        self.buf.append(s)
        return self.stream.write(s)

    def flush(self):
        return self.stream.flush()


def _fatal_line(text):
    """Вытащить причину из вывода esptool («A fatal error occurred: ...»)."""
    for line in text.splitlines():
        if "a fatal error occurred" in line.lower():
            reason = line.split(":", 1)[-1].strip()
            return reason or line.strip()
    return None


def _verified_write_lost_port_during_reset(argv, output, error):
    """Recognize Windows USB re-enumeration after all image hashes verified."""
    if "write-flash" not in argv or "Cannot configure port" not in str(error) or ", 433)" not in str(error):
        return False
    if "Hard resetting with a watchdog" not in output:
        return False
    images = sum(bool(re.fullmatch(r"0x[0-9a-fA-F]+", value))
                 for value in argv[argv.index("write-flash") + 1:])
    return images > 0 and output.count("Hash of data verified.") == images


def run_esptool(argv, esp=None):
    try:
        import esptool
    except ImportError:
        return None, "нет модуля esptool (дома: pip install -r requirements.txt)"
    tee_out, tee_err = _Tee(sys.stdout), _Tee(sys.stderr)
    old_out, old_err = sys.stdout, sys.stderr
    sys.stdout, sys.stderr = tee_out, tee_err
    try:
        if esp is None:
            esptool.main(argv)
        else:
            esptool.main(argv, esp=esp)
    except SystemExit as e:
        code = e.code
        code = 0 if code in (None, 0) else int(code)
        if code == 0:
            return 0, None
        out = "".join(tee_out.buf) + "".join(tee_err.buf)
        return code, _fatal_line(out) or f"esptool завершён с кодом {code}"
    except Exception as e:
        output = "".join(tee_out.buf) + "".join(tee_err.buf)
        if _verified_write_lost_port_during_reset(argv, output, e):
            print("Все образы проверены. USB-порт отключился во время перезапуска ПДА.")
            return 0, None
        return None, f"esptool: {e}"
    finally:
        sys.stdout, sys.stderr = old_out, old_err
    return 0, None


def reset_modes_for_port(port, vid_hint=None):
    """Choose and log the reset sequence for the selected USB interface.

    A GUI port entry already contains VID/PID when pySerial can see USB
    descriptors. Keep that VID as a hint instead of re-enumerating the port
    later in the worker thread (the native USB device may re-enumerate).
    """
    vid = vid_hint
    found = None
    if vid is None:
        ports, err = list_serial_ports()
        if not err:
            for p in ports or ():
                if (p.device or "").casefold() == (port or "").casefold():
                    found = p
                    vid = p.vid
                    break
            if found is not None:
                suffix = f"; VID={vid:04X}" if vid is not None else "; VID/PID не определены"
                print(f"USB-интерфейс: {describe(found)}{suffix}")
            else:
                print(f"USB-интерфейс: {port}; VID/PID не удалось определить")
        else:
            print(f"USB-интерфейс: {port}; не удалось перечислить USB-порты: {err}")
    else:
        print(f"USB-интерфейс: {port}; VID={vid:04X} (получен при выборе порта)")

    if vid == VID_ESP_JTAG:
        before, after = "usb-reset", "watchdog-reset"
    else:
        before, after = "default-reset", "hard-reset"
    print(f"Последовательность esptool: --before {before}, --after {after}")
    return before, after


def global_argv(m, port, baud, after=None, vid_hint=None):
    modes = m.get("_reset_modes")
    before, default_after = modes if modes else reset_modes_for_port(port, vid_hint)
    return [
        "--chip", str(m.get("chip", "esp32s3")),
        "--port", port,
        "--baud", str(baud),
        "--before", before,
        "--after", after or default_after,
    ]


LAYOUT_IMAGES = frozenset(("bootloader.bin", "partitions.bin"))


def is_layout_image(part):
    """Images that are not needed for a normal application switch."""
    return os.path.basename(part["file"]).lower() in LAYOUT_IMAGES


def validate_application_image(parts, entries):
    """Require the app image to fit ota_0 (app0) at 0x10000."""
    apps = [p for p in parts
            if os.path.basename(p["file"]).lower() == "firmware.bin" and
            p["offset"] == 0x10000 and p["tag"] == ""]
    if len(apps) != 1:
        raise ValueError("пакет должен содержать один firmware.bin по адресу 0x10000")
    app_parts = [e for e in entries
                 if e[3] == 0 and e[4] == 0x10 and e[0] == 0x10000]
    if len(app_parts) != 1:
        raise ValueError("в таблице нет единственного ota_0/app0 по адресу 0x10000")
    if os.path.getsize(apps[0]["file"]) > app_parts[0][1]:
        raise ValueError("firmware.bin больше ota_0/app0")


def validate_boot_app0(parts, entries):
    """Require the full OTA selector image used to boot the freshly written app0."""
    matches = [p for p in parts
               if os.path.basename(p["file"]).lower() == "boot_app0.bin" and
               p["offset"] == 0xE000 and p["tag"] == ""]
    if len(matches) != 1:
        raise ValueError("пакет должен содержать один boot_app0.bin по адресу 0xE000")
    ota = [e for e in entries if e[2].lower() == "otadata" and e[0] == 0xE000]
    if len(ota) != 1 or os.path.getsize(matches[0]["file"]) != ota[0][1]:
        raise ValueError("boot_app0.bin должен полностью совпадать с разделом otadata")


def _unique_partition(entries, *, label, typ, subtype, offset):
    """Find one well-known persistent/system partition by its stable identity."""
    matches = [e for e in entries
               if e[0] == offset and e[2].lower() == label and e[3] == typ and e[4] == subtype]
    if len(matches) != 1:
        raise ValueError(f"в таблице нет единственного раздела {label} по адресу {offset:#x}")
    return matches[0]


def validate_cross_flash_layout(parts, package_entries, device_entries):
    """Check only the partitions that must be shared for safe Horizon <-> Hermes swaps.

    Normal application updates never write the bootloader, partition table, NVS,
    or LittleFS. Therefore unrelated partitions (for example app1/coredump) may
    differ, while the app0/otadata/NVS/LittleFS contract remains stable.
    """
    validate_application_image(parts, device_entries)
    validate_boot_app0(parts, device_entries)

    # Meshtastic preferences, the OTA selector, and LittleFS are shared state.
    # Their physical identity and size must match so the new app sees the same
    # settings/files without relocating or formatting any user data.
    persistent = (
        ("nvs", 1, 2, 0x9000),
        ("otadata", 1, 0, 0xE000),
    )
    for label, typ, subtype, offset in persistent:
        packaged = _unique_partition(package_entries, label=label, typ=typ,
                                     subtype=subtype, offset=offset)
        installed = _unique_partition(device_entries, label=label, typ=typ,
                                      subtype=subtype, offset=offset)
        if packaged != installed:
            raise ValueError(f"раздел {label} на устройстве отличается от пакета")

    package_fs = find_data_partition(package_entries)
    device_fs = find_data_partition(device_entries)
    if package_fs != device_fs:
        raise ValueError("раздел LittleFS на устройстве отличается от пакета "
                         "(адрес, размер или метка); файловую систему нельзя безопасно сохранить")
    package_fs_entry = next(e for e in package_entries
                            if e[0] == package_fs[0] and e[2].lower() == package_fs[2].lower())
    device_fs_entry = next(e for e in device_entries
                           if e[0] == device_fs[0] and e[2].lower() == device_fs[2].lower())
    if package_fs_entry != device_fs_entry:
        raise ValueError("тип/подтип/флаги раздела LittleFS отличаются; файловую систему нельзя безопасно сохранить")


def validate_layout_images(parts):
    """A deliberate layout rewrite must include both bootloader and table."""
    names = {os.path.basename(p["file"]).lower() for p in parts}
    if not {"bootloader.bin", "partitions.bin"} <= names:
        raise ValueError("для записи разметки нужны bootloader.bin и partitions.bin")


def read_device_table(base, path, execute, port, panel, preentered_download, port_vid):
    """Retry reads only on the same confirmed transport, never a write."""
    read_command = base + ["read-flash", "0x8000", "0x1000", path]
    confirmed = preentered_download and port_vid in VID_PREFERRED
    link = "USB-C (CH340K)" if panel == "50" else "USB J2"
    for attempt in range(3):
        if attempt:
            print(f"{link}: повтор чтения таблицы {attempt + 1}/3 на {port}.")
            time.sleep(0.25 * attempt)
            if os.path.exists(path):
                os.unlink(path)
        code, err = execute(read_command)
        if err or code != 0:
            reason = str(err).casefold()
            if confirmed and attempt < 2 and any(token in reason for token in
                    ("write timeout", "read timeout", "expected 0x1000", "incomplete", "short read",
                     "digest mismatch", "expected digest", "read more than expected")):
                continue
            raise RuntimeError(fail_text("Не удалось прочитать таблицу ПДА; запись запрещена", code, err,
                                         buttonless=preentered_download) +
                               f" Проверьте подключение {link}. Не включайте стирание для обхода проверки.")
        try:
            size = os.path.getsize(path)
            if size != BLOCK:
                raise ValueError(f"таблица разделов прочитана не полностью ({size:#x} из {BLOCK:#x})")
            return read_partition_table(path)
        except (OSError, ValueError) as error:
            if not confirmed or attempt == 2:
                raise ValueError(f"{link}: {error}; запись запрещена") from error
            print(error)


def prepare_firmware(m, port, baud, skip_fs, write_layout=False, erase_all=False,
                     port_vid=None, preentered_download=False, transport_class=None):
    """Preflight before any erase/write; return whether ESP is left in download mode.

    The default update writes the application and boot_app0 OTA selector only.
    Bootloader, partition table, NVS and LittleFS are preserved so Horizon and
    Hermes can be swapped without changing the persistent data layout.
    """
    package_entries, _ = validate_firmware_layout(m)
    validate_application_image(m["parts"], package_entries)
    validate_boot_app0(m["parts"], package_entries)
    if not skip_fs and not any(p["tag"] == "fs" for p in m["parts"]):
        raise ValueError("в пакете нет ФС для полной очистки")
    if write_layout:
        validate_layout_images(m["parts"])

    # Resolve USB reset behavior exactly once and keep it through preflight,
    # erase (when explicitly requested), and the subsequent flash write.
    m.pop("_reset_modes", None)
    m["_reset_modes"] = (("no-reset", "watchdog-reset") if preentered_download
                         else reset_modes_for_port(port, vid_hint=port_vid))
    if preentered_download:
        print("Переход в загрузчик уже выполнен; повторный сброс пропускается.")

    if erase_all:
        if skip_fs:
            raise ValueError("полное стирание и сохранение ФС несовместимы")
        if not write_layout:
            raise ValueError("полное стирание требует --write-layout (загрузчик и таблица разделов)")
        return False  # blank/new device: package layout is the source of truth

    print("Проверяю таблицу разделов ПДА перед записью...")
    read_baud = min(baud, PREFLIGHT_BAUD)
    print(f"Чтение таблицы: {read_baud} бод (запись выбрана: {baud}).")
    # Read preflight on the native USB-Serial/JTAG port must use usb-reset,
    # not DTR/RTS default-reset. Leave ROM download mode active for the write.
    if transport_class is not None:
        transport = transport_class(sys.modules[__name__], m, port, read_baud, port_vid)
        base = transport.argv(after="no-reset")
        execute = transport.run
    else:
        base = global_argv(m, port, read_baud, after="no-reset")
        execute = run_esptool
    print(f"Проверка таблицы: --before {base[base.index('--before') + 1]}, "
          f"--after {base[base.index('--after') + 1]}")
    with tempfile.TemporaryDirectory(prefix="hz-fw-check-") as tmp:
        path = os.path.join(tmp, "device-partitions.bin")
        device_entries = read_device_table(base, path, execute, port, m.get("panel"),
                                           preentered_download, port_vid)
        try:
            device_fs = find_data_partition(device_entries)
            if any(offset + size > 0x1000000 for offset, size, *_ in device_entries):
                raise ValueError("раздел на ПДА выходит за границы flash 16 МБ")

            if write_layout:
                # The user explicitly requested a partition-table/bootloader rewrite.
                # That destructive operation is allowed only for an already identical
                # layout; a different layout requires the explicit full-chip recovery.
                normalize = lambda entries: {
                    (off, size, label.lower(), typ, subtype, flags)
                    for off, size, label, typ, subtype, flags in entries
                }
                if normalize(device_entries) != normalize(package_entries):
                    raise ValueError("при --write-layout таблица устройства должна полностью совпадать с пакетом")
                print("Полная таблица разделов совпадает; разрешена явная запись загрузчика и таблицы.")
            else:
                validate_cross_flash_layout(m["parts"], package_entries, device_entries)
                print("Совместимый переход прошивок: app0, otadata, NVS и LittleFS совпадают; остальные разделы не трогаем.")

            # Validate only images that will actually be written. The normal
            # path skips FS and layout images; it must not reject an unrelated
            # old app1/coredump layout that remains untouched.
            write_parts = [
                p for p in m["parts"]
                if (not skip_fs or p["tag"] != "fs") and
                   (write_layout or not is_layout_image(p))
            ]
            _validate_parts_against_table(write_parts, device_entries, device_fs)
        except (OSError, ValueError) as e:
            raise ValueError(f"{e}; запись запрещена. ПДА может оставаться в режиме прошивки — нажми RST") from e
    return True


def build_write_argv(m, port, baud, skip_fs, write_layout=False, initial_no_reset=False, *, erase_all=False):
    base = global_argv(m, port, baud)
    if initial_no_reset:
        base[base.index("--before") + 1] = "no-reset"
    print(f"Запись: --before {base[base.index('--before') + 1]}, "
          f"--after {base[base.index('--after') + 1]}")
    argv = base + [
        "write-flash",
        "-z",
        "--flash-mode", str(m.get("flash_mode", "qio")),
        "--flash-freq", str(m.get("flash_freq", "80m")),
        "--flash-size", str(m.get("flash_size", "16MB")),
    ]
    if erase_all:
        if skip_fs or not write_layout:
            raise ValueError("Полное стирание требует записи загрузчика, разметки и LittleFS.")
        argv.append("--erase-all")
    for p in m["parts"]:
        name = os.path.basename(p["file"]).lower()
        if skip_fs and p["tag"] == "fs":
            print(f"  пропуск (данные LittleFS сохраняем): {name}")
            continue
        if not write_layout and is_layout_image(p):
            print(f"  пропуск (загрузчик и таблицу разделов сохраняем): {name}")
            continue
        argv += [hex(p["offset"]), p["file"]]
    return argv


class PreflightRejected(RuntimeError):
    """Firmware write has not started. The serial session closes before GUI probing."""


def program_firmware(m, port, baud, skip_fs, write_layout=False, erase_all=False, *,
                     port_vid=None, preentered_download=False, writing=None):
    from device_transport import EspToolTransport

    uart_board = m.get("panel") == "50"
    api = sys.modules[__name__]
    with ExitStack() as stack:
        transport = None

        def preflight_transport(api, manifest, selected_port, read_baud, vid):
            nonlocal transport
            if not uart_board:
                return EspToolTransport(api, manifest, selected_port, read_baud, vid)
            transport = stack.enter_context(EspToolTransport(
                api, manifest, selected_port, read_baud, vid, keep_uart_session=True,
            ).session())
            return transport

        try:
            initial_no_reset = prepare_firmware(
                m, port, baud, skip_fs, write_layout, erase_all, port_vid=port_vid,
                preentered_download=preentered_download, transport_class=preflight_transport,
            )
            if transport is not None:
                transport.select_write_baud(baud)
        except (RuntimeError, ValueError, OSError) as error:
            if transport is not None and transport.can_restart():
                try:
                    transport.restart_without_write()
                except Exception as reset_error:
                    print(f"Не удалось перезапустить ПДА: {reset_error}")
            if preentered_download:
                raise PreflightRejected(str(error)) from error
            raise
        if writing:
            writing()
        argv = build_write_argv(m, port, baud, skip_fs, write_layout, initial_no_reset, erase_all=erase_all)
        if transport is None and uart_board:
            transport = stack.enter_context(EspToolTransport(
                api, m, port, baud, port_vid, keep_uart_session=True,
            ).session())
        if transport is None:
            return run_esptool(argv)
        # Raise on a failed write inside the session so it closes without
        # resetting into an unverified application.
        transport.run_checked(argv, "Запись прошивки")
        return 0, None


def pause_if_needed(args):
    if os.name == "nt" and not args.no_pause:
        try:
            if sys.stdin.isatty():
                input("Нажми Enter, чтобы закрыть...")
        except (EOFError, KeyboardInterrupt):
            pass


def main(argv=None):
    win_console_utf8()
    ap = argparse.ArgumentParser(
        prog=APP, description="Полевая прошивка ПДА «Горизонт» через USB платы, без VSCode и интернета."
    )
    ap.add_argument("--package", help="папка пакета прошивки (по умолчанию - автопоиск рядом)")
    ap.add_argument("--port", help="COM-порт (по умолчанию - автоопределение)")
    ap.add_argument("--baud", type=int, default=0,
                    help="скорость (по умолчанию из пакета; при ошибках - 460800/115200)")
    ap.add_argument("--list-ports", action="store_true", help="показать COM-порты и выйти")
    ap.add_argument("--skip-fs", action="store_true",
                    help="устаревший ключ: ФС теперь сохраняется по умолчанию")
    ap.add_argument("--write-fs", action="store_true",
                    help="ОПАСНО: заменить LittleFS из пакета и удалить пользовательские данные")
    ap.add_argument("--write-layout", action="store_true",
                    help="ОПАСНО: переписать загрузчик и таблицу разделов (для восстановления/смены разметки)")
    ap.add_argument("--erase-all", action="store_true",
                    help="стереть весь чип перед записью (только чистая/восстанавливаемая плата)")
    ap.add_argument("--manual-boot", action="store_true",
                    help="ПДА уже переведён в ROM через BOOT+RESET")
    ap.add_argument("--no-pause", action="store_true", help="не ждать Enter в конце (для скриптов)")
    args = ap.parse_args(argv)

    if args.list_ports:
        ports, err = list_serial_ports()
        if err:
            print(f"ОШИБКА: {err}")
            return 1
        if not ports:
            print("COM-порты не найдены.")
        for p in ports:
            print(f"  {describe(p)}")
        return 0

    print(f"{APP}: прошивка ПДА «Горизонт»")
    pkgdir, err = find_package(args.package)
    if err:
        print(f"ОШИБКА: {err}")
        pause_if_needed(args)
        return 1
    m, err = load_manifest(pkgdir)
    if err:
        print(f"ОШИБКА: {err}")
        pause_if_needed(args)
        return 1
    baud = args.baud or int(m.get("baud", 921600))
    port, err = pick_port(args.port)
    if err:
        print(f"ОШИБКА: {err}")
        pause_if_needed(args)
        return 1

    if args.skip_fs and args.write_fs:
        print("ОШИБКА: --skip-fs и --write-fs несовместимы")
        return 1
    if args.erase_all and not args.write_layout:
        print("ОШИБКА: полное стирание требует --write-layout (загрузчик и таблица разделов)")
        return 1
    if args.erase_all and not args.write_fs:
        print("ОШИБКА: полное стирание удалит пользовательские данные; укажи --write-fs явно")
        return 1
    if args.write_layout:
        try:
            validate_layout_images(m["parts"])
        except ValueError as e:
            print(f"ОШИБКА: {e}")
            return 1
    if args.write_fs and not any(p["tag"] == "fs" for p in m["parts"]):
        print("ОШИБКА: в пакете нет ФС для полной очистки")
        return 1

    print(f"Пакет: {m.get('name', os.path.basename(pkgdir))} ({pkgdir})")
    print(f"Прошивка: v{m.get('fw_version', '?')}")
    print(f"Плата: {panel_label(m)}")
    print(f"Порт: {port}, скорость: {baud}")
    print("Состав:")
    for p in m["parts"]:
        tag = " [FS]" if p["tag"] == "fs" else ""
        print(f"  {p['offset']:#08x}  {os.path.basename(p['file'])}{tag}")

    try:
        entered = args.manual_boot
        panel = m.get("panel")
        if panel not in ("35", "50"):
            raise ValueError("В пакете не указана поддерживаемая модель панели. Запись запрещена.")
        tools_folder = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
        if tools_folder not in sys.path:
            sys.path.insert(0, tools_folder)
        from service_center.device_service import (enter_uart_download, probe_device_info,
                                                   probe_restarted_device, verify_running_version)

        info = None
        if not entered:
            if panel == "50":
                info = enter_uart_download(port, panel)
                entered = True
            else:
                # Both boards share a partition layout. Check the running device
                # before esptool resets it and the model can no longer be read.
                info = probe_device_info(port)
                if not info:
                    raise ValueError("Модель ПДА не подтверждена по USB J2. Проверь подключение. "
                                     "Для пустой платы используй BOOT+RESET и --manual-boot.")
                if info.get("panel") != panel:
                    raise ValueError("ПДА сообщил другую модель панели. Запись запрещена.")
        code, err = program_firmware(
            m, port, baud, not args.write_fs, args.write_layout, args.erase_all,
            preentered_download=entered, writing=lambda: print("Записываю прошивку…"),
        )
    except (OSError, ValueError, RuntimeError) as e:
        print(f"ОШИБКА: {e}")
        pause_if_needed(args)
        return 1

    if err or code != 0:
        print(f"ОШИБКА: запись не удалась: {err or f'esptool код {code}'}")
        print("Подсказки: другой кабель/порт USB, --baud 460800, зажать BOOT на время старта.")
        pause_if_needed(args)
        return 1
    target = m.get("fw_version")
    if target and target != "unknown":
        try:
            verify_running_version(probe_restarted_device(port, panel, info), target)
        except (OSError, ValueError) as error:
            print(f"Запись завершена. {error}")
            pause_if_needed(args)
            return 1
        print(f"ПДА подтвердил запуск Horizon OS {target}.")
    else:
        print("Прошивка записана. Версия пакета неизвестна. Проверь запуск устройства.")
    pause_if_needed(args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
