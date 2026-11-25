"""ESP partition-table validation shared by firmware and data updates.

MD5 is checked only for corruption/format compatibility, not authenticity.
"""
import hashlib
import struct

BLOCK = 4096


def read_partition_table(path):
    """Проверить таблицу ESP и вернуть записи (offset, size, label, type, subtype, flags).

    Таблица занимает до 0xC00 байт в секторе 0x1000; оставшееся место
    может содержать подпись Secure Boot. Старые таблицы могут не иметь MD5;
    если MD5 присутствует, его обязательно проверяем. Это контроль ошибок,
    а не криптографическое подтверждение подлинности.
    """
    with open(path, "rb") as f:
        raw = f.read(0x1001)
    if len(raw) < 64 or len(raw) > 0x1000 or len(raw) % 32:
        raise ValueError("Некорректный размер таблицы разделов.")
    table = raw[:0xC00]
    entries, labels = [], set()
    saw_md5 = False
    ended = False
    for pos in range(0, len(table), 32):
        rec = table[pos:pos + 32]
        if rec == b"\xff" * 32:
            if table[pos:] != b"\xff" * (len(table) - pos):
                raise ValueError("Некорректный конец таблицы разделов.")
            ended = True
            break
        if rec[:2] == b"\xeb\xeb":
            if saw_md5 or not entries or rec[:16] != b"\xeb\xeb" + b"\xff" * 14:
                raise ValueError("Некорректный MD5 таблицы разделов.")
            # MD5 здесь только для совместимости с форматом ESP, не для безопасности.
            if hashlib.md5(table[:pos], usedforsecurity=False).digest() != rec[16:]:
                raise ValueError("Не совпадает MD5 таблицы разделов.")
            saw_md5 = True
            continue
        if rec[:2] != b"\xaa\x50" or saw_md5:
            raise ValueError("Некорректная запись таблицы разделов.")
        _magic, typ, subtype, offset, size, raw_label, flags = struct.unpack("<HBBII16sI", rec)
        label_bytes, separator, padding = raw_label.partition(b"\0")
        try:
            label = label_bytes.decode("utf-8")
        except UnicodeDecodeError as exc:
            raise ValueError("Некорректная метка раздела.") from exc
        if (not label or any(ord(c) < 32 or ord(c) == 127 for c in label) or
                (separator and any(padding)) or label in labels or not size or
                offset < 0x9000 or offset % BLOCK or offset + size > 0x100000000 or
                (typ == 0 and (offset % 0x10000 or size % BLOCK))):
            raise ValueError("Некорректная метка или границы раздела.")
        labels.add(label)
        entries.append((offset, size, label, typ, subtype, flags))
    if not ended or not entries:
        raise ValueError("Таблица разделов не завершена.")
    ordered = sorted(entries)
    if any(a[0] + a[1] > b[0] for a, b in zip(ordered, ordered[1:])):
        raise ValueError("Разделы пересекаются.")
    return entries


def find_data_partition(entries):
    candidates = [p for p in entries if p[2].lower() in ("spiffs", "littlefs")]
    if len(candidates) != 1:
        raise ValueError("Нужен единственный раздел LittleFS с меткой spiffs или littlefs.")
    offset, size, label, typ, subtype, flags = candidates[0]
    if (typ != 1 or subtype not in (0x82, 0x83) or flags != 0 or
            offset < 0x10000 or size < BLOCK * 4 or size % BLOCK or offset + size > 0x1000000):
        raise ValueError("Неподходящий тип, флаги или границы раздела LittleFS.")
    return offset, size, label


def read_data_partition(path):
    return find_data_partition(read_partition_table(path))
