#!/usr/bin/env python3
"""Оверлей ПДА «Гермес» поверх дерева прошивки Meshtastic.

Копирование файлов + точечные патчи FSCommon.h и NodeDB.cpp - БЕЗ правок
platformio.ini и БЕЗ форка прошивки. Оригиналы сохраняются в .stock-germes;
неизвестный исходник или повреждённая копия останавливают наложение.
Сборка после наложения - стоковым env Meshtastic для нужной панели Elecrow.
Раньше это был 3.5", теперь проект живёт на планшетах: env и класс панели
выбираются флагом --panel (35/50/70), по умолчанию 70 (7.0" Advance).

Что копируется (подробности в fw/README.md):
 1. src/germes/*.h|*.cpp|*.c       -> <fw>/src/germes/
 2. fw/vendor/**                     -> <fw>/src/germes/** (NodeStore, с подпапками)
 3. variants/elecrow-adv-{35,50,70}/config.h -> <fw>/src/germes/config.h (класс панели)
 4. fw/germes_target_firmware.h      -> <fw>/src/germes/germes_target.h (вкус!)
 5. fw/tftSetup_germes.cpp          -> <fw>/src/graphics/tftSetup.cpp (бекап .stock)
 6. FSCommon.h: не форматировать ФС при сбое монтирования (с бекапом).
 7. NodeDB.cpp: не форматировать общую ФС и не удалять старый nodes.proto
    перед записью нового (с бекапом; это не полная гарантия сохранности).
 8. Boot-заливка в установленном device-ui: зелёный -> чёрный (идемпотентно).

Использование (Windows, PowerShell, из клона прошивки на теге v2.8.1):
  pio pkg install -e elecrow-adv1-43-50-70-tft
  python C:\\path\\to\\ptp-germes\\fw\\overlay.py --fw . --panel 70
  pio run -e elecrow-adv1-43-50-70-tft

Откат: overlay.py --fw . --revert
"""
import argparse
import glob
import hashlib
import os
import shutil
import sys
import tempfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FW_PIN_TAG = "v2.8.1"
DEVICEUI_PIN = "f77bb709cd83449467520d14344308c63690b624"  # device-ui в прошивке v2.8.1
# Стоковые env Meshtastic, которые умеют панели Elecrow series Advance.
# 3.5" - старый отдельный env, 5"/7" - общий env с CROW_SELECT.
ENVS = {
    "35": "elecrow-adv-35-tft",
    "50": "elecrow-adv1-43-50-70-tft",
    "70": "elecrow-adv1-43-50-70-tft",
}
# Свои env Гермеса (в его platformio.ini): три отдельные сборки - три разные
# прошивки, а не один образ с рантайм-выбором панели. Внутри env разница
# только в -D GERMES_PANEL_* и -I variants/...; собранный образ надо лить
# ТОЛЬКО на свою диагональ.
GERMES_ENVS = {
    "35": "elecrow-adv-35-germes",
    "50": "elecrow-adv-50-germes",
    "70": "elecrow-adv-70-germes",
}
VARIANTS = {
    "35": "elecrow-adv-35",
    "50": "elecrow-adv-50",
    "70": "elecrow-adv-70",
}
PANEL = "70"
ENV = ENVS[PANEL]


def detect_panel(path):
    """Панель по пути каталога сборки PIO (.pio/build/<env>).

    build.py зовёт оверлей ПОСЛЕ 'pio pkg install', но панель нужна уже при
    копировании config.h. Читаем из имени env, чтобы не гадать: env содержит
    «-35-», «-50-» или «-70-». Не нашли - None (тогда решает --panel).
    """
    low = os.path.basename(os.path.normpath(path)).lower()
    # Общий env стоковой прошивки (elecrow-adv1-43-50-70-tft) обслуживает
    # сразу 4.3/5.0/7.0 и панель по имени не определить - не угадываем.
    if "-43-50-70" in low:
        return None
    for key in ("35", "50", "70"):
        if f"-{key}-" in low or low.endswith(f"-{key}"):
            return key
    return None

BOOT_OLD = "color565(0x3D, 0xDA, 0x83)"
BOOT_NEW = "color565(0x00, 0x00, 0x00)"
FS_OLD = b"#define FSBegin() FSCom.begin(true) // format on failure"
FS_SAFE = b"#define FSBegin() FSCom.begin(false) // Germes: preserve user data on mount failure"

# Проверяем не только кусок для замены: иначе изменённый апстрим мог бы
# добавить другой путь форматирования и при этом «успешно» пройти патч.
# SHA-256 исходных файлов из Meshtastic v2.8.1, commit 8e6a88d06f44cad26f1e8d7cd402939ccacb9b4c.
# CRLF Windows нормализуется к LF для проверки, но при записи сохраняется.
FS_SHA256 = "cdbe60c178bb075127ed2c2c0f77a5350591fe2c34119fd1711136a856b6a042"
NODEDB_SHA256 = "82c1491c1542fb96e28a653b1e8e381f44996ff67d5c2256d3564bf990f9534c"
# Запись nodes.proto зависит и от этих неизменяемых реализаций: SafeFile не
# удаляет старый файл при fullAtomic, writecb сообщает о короткой записи, а
# renameFile делегирует замену ФС. Если они изменятся, проверка останавливает
# сборку до наложения; сами файлы оверлей не меняет.
WRITE_DEPENDENCIES = {
    "src/SafeFile.cpp": "f192b2afda5d845726b1ee25ca1c9c3a48f0b48bffbda57d7305a823a6574270",
    "src/SafeFile.h": "8b45416ad8057c2f4a3b27771a3662a33c8efb8dff9b71b7bd3c328842a64560",
    "src/FSCommon.cpp": "6fd90535f73f3bc159efc4ab17b3a6bfe94cb00df2e74dbc5c5dc139300aed81",
    "src/mesh/mesh-pb-constants.cpp": "f73653753fd8099542dd0df0c6317368f2d7a079cdaf3e7c124dcf667efe69a2",
}

NODEDB_FORMAT_OLD = b'''        LOG_ERROR("Save to disk failed and the filesystem is unreadable, formatting");
#ifdef MESHTASTIC_ENCRYPTED_STORAGE
        // The format takes the DEK with it, and without it the resave below would land the keys in plaintext.
        const bool lockdownWasActive = EncryptedStorage::isLockdownActive();
#else
        const bool lockdownWasActive = false;
#endif
        spiLock->lock();
        const bool formatted = fsFormat();
        spiLock->unlock();
#ifdef ARCH_RP2040
        // The five-segment resave below needs a budget of its own.
        watchdog_update();
#endif

        // The format took every segment, not just the ones asked for, so all of them must land again.
        if (!formatted)
            LOG_ERROR("Filesystem format failed");
        else if (lockdownWasActive)
            LOG_ERROR("Lockdown DEK formatted away, not resaving in plaintext");
        else
            success = saveToDiskNoRetry(SEGMENT_CONFIG | SEGMENT_MODULECONFIG | SEGMENT_DEVICESTATE | SEGMENT_CHANNELS |
                                        SEGMENT_NODEDATABASE);

        RECORD_CRITICALERROR(success ? meshtastic_CriticalErrorCode_FLASH_CORRUPTION_RECOVERABLE
                                     : meshtastic_CriticalErrorCode_FLASH_CORRUPTION_UNRECOVERABLE);'''
NODEDB_FORMAT_SAFE = b'''        // Germes: this LittleFS also contains the user's messages and settings.
        // A failed read does not authorize erasing it. Surface the failed save.
        LOG_ERROR("Save to disk failed and filesystem is unreadable; not formatting");
        GermesStorageFault::noteRadioSaveFailure();
        return false;'''


def unsafe_power_patch(indent):
    old = (b'\n' + indent + b'LOG_ERROR("saveToDisk() on unsafe device power level");\n' +
           indent + b'return false;')
    safe = (b'\n' + indent + b'LOG_ERROR("saveToDisk() on unsafe device power level");\n' +
            indent + b'if (saveWhat != 0)\n' + indent + b'    GermesStorageFault::noteRadioSaveFailure();\n' +
            indent + b'return false;')
    return old, safe


NODEDB_RETRY_COMMENT_OLD = b'''    // A failed write is far more often a busy SoftDevice or a sagging rail than a corrupt filesystem,
    // and the format below takes every file with it, so retry first and never format on a low rail.'''
NODEDB_RETRY_COMMENT_SAFE = b'''    // A failed write may be transient or caused by unsafe power. Retry first;
    // Germes never formats the shared filesystem from this path.'''
NODEDB_PROBE_COMMENT_OLD = b'        // The format below takes every file with it, so spend one read proving it is warranted.'
NODEDB_PROBE_COMMENT_SAFE = b'        // Probe for diagnosis only; neither result authorizes formatting.'
NODEDB_XMODEM_COMMENT_OLD = b'''    // Defer (don't fail) while xmodem holds the prefs file handle. Returning false
    // would propagate through saveToDisk() and trigger fsFormat() mid-transfer.'''
NODEDB_XMODEM_COMMENT_SAFE = b'''    // Defer (don't fail) while xmodem holds the prefs file handle. Returning false
    // would propagate through saveToDisk() and cause retries mid-transfer.'''
NODEDB_WARM_COMMENT_OLD = b'''    // Same cadence as the node DB; failure is logged but must not propagate -
    // a false return from here would trigger saveToDisk()'s fsFormat() path.'''
NODEDB_WARM_COMMENT_SAFE = b'''    // Same cadence as the node DB; upstream logs warm-store failure but does
    // not propagate it. Germes' radio-save indicator does not cover that failure.'''
NODEDB_READABLE_OLD = b'''        if (filesystemStillReadable()) {
            LOG_ERROR("Save to disk failed but the filesystem still reads, not formatting (full or busy?)");
            return false;
        }'''
NODEDB_READABLE_SAFE = b'''        if (filesystemStillReadable()) {
            LOG_ERROR("Save to disk failed but the filesystem still reads, not formatting (full or busy?)");
            GermesStorageFault::noteRadioSaveFailure();
            return false;
        }'''
NODEDB_INCLUDE_OLD = b'#include "NodeDB.h"\n'
NODEDB_INCLUDE_SAFE = b'#include "NodeDB.h"\n#include "germes/GermesStorageFault.h"\n'
NODEDB_PROTO_OLD = b'''#ifdef FSCom
    auto f = SafeFile(filename, fullAtomic);

    LOG_INFO("Save %s", filename);
    pb_ostream_t stream = {&writecb, static_cast<Print *>(&f), protoSize};

    if (!pb_encode(&stream, fields, dest_struct)) {
        LOG_ERROR("Can't encode protobuf %s", PB_GET_ERROR(&stream));
    } else {
        okay = true;
    }

    bool writeSucceeded = f.close();

    if (!okay || !writeSucceeded) {
        LOG_ERROR("Can't write prefs");
    }
    okay &= writeSucceeded;
#else'''
NODEDB_PROTO_SAFE = b'''#ifdef FSCom
    bool writeSucceeded = false;
    bool closeUnderLock = false;
    {
        auto f = SafeFile(filename, fullAtomic);

        LOG_INFO("Save %s", filename);
        pb_ostream_t stream = {&writecb, static_cast<Print *>(&f), protoSize};

        if (!pb_encode(&stream, fields, dest_struct)) {
            LOG_ERROR("Can't encode protobuf %s", PB_GET_ERROR(&stream));
        } else {
            okay = true;
        }

        if (!okay && fullAtomic) {
            // SafeFile::close() would rename even a partially encoded temp file.
            // Instead let its File destructor close without a rename, while
            // holding the same lock used by the regular close path.
            spiLock->lock();
            closeUnderLock = true;
        } else {
            writeSucceeded = f.close();
        }
    } // the temporary File is closed here; the old file is not replaced on abort
    if (closeUnderLock)
        spiLock->unlock();
    if (!okay || !writeSucceeded) {
        LOG_ERROR("Can't write prefs");
    }
    okay &= writeSucceeded;
#else'''
NODEDB_WRITE_OLD = b'''    bool ok = saveProto(nodeDatabaseFileName, nodeDatabaseSize, &meshtastic_NodeDatabase_msg, &nodeDatabase, false);'''
NODEDB_WRITE_SAFE = b'''    // Germes: keep the previous nodes.proto while writing a temporary copy.
    // A full filesystem can now reject the save instead of deleting the old file.
    bool ok = saveProto(nodeDatabaseFileName, nodeDatabaseSize, &meshtastic_NodeDatabase_msg, &nodeDatabase, true);
    if (!ok)
        GermesStorageFault::noteRadioSaveFailure();'''
NODEDB_WRITE_POWER_OLD = b'''        LOG_ERROR("saveNodeDatabaseToDisk() on unsafe device power level");
        return false;'''
NODEDB_WRITE_POWER_SAFE = b'''        LOG_ERROR("saveNodeDatabaseToDisk() on unsafe device power level");
        GermesStorageFault::noteRadioSaveFailure();
        return false;'''
# (original, replacement, expected occurrence count). The reverse patch must
# reproduce the exact pinned SHA; --force never bypasses these checks.
FS_PATCHES = ((FS_OLD, FS_SAFE, 1),)
NODEDB_PATCHES = (
    (NODEDB_INCLUDE_OLD, NODEDB_INCLUDE_SAFE, 1),
    (NODEDB_PROTO_OLD, NODEDB_PROTO_SAFE, 1),
    (NODEDB_WRITE_OLD, NODEDB_WRITE_SAFE, 1),
    (NODEDB_WRITE_POWER_OLD, NODEDB_WRITE_POWER_SAFE, 1),
    (*unsafe_power_patch(b'        '), 1),
    (*unsafe_power_patch(b'            '), 2),
    (NODEDB_RETRY_COMMENT_OLD, NODEDB_RETRY_COMMENT_SAFE, 1),
    (NODEDB_PROBE_COMMENT_OLD, NODEDB_PROBE_COMMENT_SAFE, 1),
    (NODEDB_XMODEM_COMMENT_OLD, NODEDB_XMODEM_COMMENT_SAFE, 1),
    (NODEDB_WARM_COMMENT_OLD, NODEDB_WARM_COMMENT_SAFE, 1),
    (NODEDB_READABLE_OLD, NODEDB_READABLE_SAFE, 1),
    (NODEDB_FORMAT_OLD, NODEDB_FORMAT_SAFE, 1),
)


def normalized_source(raw, path):
    """Reject mixed/unsupported line endings; preserve a Windows checkout's CRLF."""
    crlf = raw.count(b"\r\n")
    text = raw.replace(b"\r\n", b"\n")
    if b"\r" in text or (crlf and crlf != raw.count(b"\n")):
        raise ValueError(f"{path}: смешанные или неподдерживаемые окончания строк")
    return text, b"\r\n" if crlf else b"\n"


def replace_checked(text, patches, reverse=False):
    sequence = reversed(patches) if reverse else patches
    for original, safe, expected in sequence:
        source, dest = (safe, original) if reverse else (original, safe)
        if text.count(source) != expected:
            raise ValueError("не совпадает число участков для патча")
        text = text.replace(source, dest)
    return text


def classify_managed(raw, path, digest, patches):
    """Only the exact pinned source or its exact reversible patch is accepted."""
    text, newline = normalized_source(raw, path)
    if hashlib.sha256(text).hexdigest() == digest:
        patched = replace_checked(text, patches)
        return "stock", patched.replace(b"\n", newline)
    try:
        restored = replace_checked(text, patches, reverse=True)
        if hashlib.sha256(restored).hexdigest() == digest and replace_checked(restored, patches) == text:
            return "patched", raw
    except ValueError:
        pass
    raise ValueError(f"{path}: исходник не совпадает с проверенным Meshtastic v2.8.1 или нашим патчем")


def read_regular(path, required=True):
    if os.path.islink(path):
        raise ValueError(f"отказ работать с символьной ссылкой: {path}")
    if not os.path.exists(path):
        if required:
            raise ValueError(f"не найден файл {path}")
        return None
    if not os.path.isfile(path):
        raise ValueError(f"это не обычный файл: {path}")
    with open(path, "rb") as f:
        return f.read()


def prepare_managed(path, digest, patches, revert=False):
    """Preflight all managed files before making any overlay/revert changes."""
    backup = path + ".stock-germes"
    raw = read_regular(path, required=not revert)
    saved = read_regular(backup, required=False)
    if saved is not None:
        stock, _ = normalized_source(saved, backup)
        if hashlib.sha256(stock).hexdigest() != digest:
            raise ValueError(f"{backup}: резервная копия не совпадает с проверенным оригиналом")
    if raw is None:
        # Only --revert may restore an accidentally removed managed file.
        return {"path": path, "backup": backup, "saved": saved, "raw": None, "state": "missing"}
    state, patched = classify_managed(raw, path, digest, patches)
    if state == "patched" and saved is None:
        raise ValueError(f"{path}: патч найден, но нет {backup}; откат небезопасен")
    return {"path": path, "backup": backup, "saved": saved, "raw": raw, "state": state, "patched": patched}


def atomic_write(path, data, mode_source):
    """Never truncate a source/backup on a failed write; make a new mtime for PIO."""
    fd, staged = tempfile.mkstemp(prefix=".germes-overlay-", dir=os.path.dirname(path))
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(data)
        shutil.copymode(mode_source, staged)
        os.replace(staged, path)
    finally:
        if os.path.exists(staged):
            os.unlink(staged)


def apply_managed(item, dry):
    if item["state"] == "patched":
        print(f"  уже применён: {item['path']}")
        return
    if not dry:
        if read_regular(item["path"]) != item["raw"]:
            raise ValueError(f"{item['path']}: файл изменился после проверки")
        if item["saved"] is None:
            # Exclusive creation never overwrites a backup created since the
            # preflight. If interrupted, an incomplete backup prevents retry.
            with open(item["backup"], "xb") as f:
                f.write(item["raw"])
            shutil.copymode(item["path"], item["backup"])
        elif read_regular(item["backup"]) != item["saved"]:
            raise ValueError(f"{item['backup']}: резервная копия изменилась после проверки")
        atomic_write(item["path"], item["patched"], item["path"])
    print(f"  {'[dry] ' if dry else ''}патч {item['path']}; оригинал .stock-germes")


def revert_managed(item, dry):
    if item["saved"] is None:
        print(f"  нет {item['backup']} - файл не изменён")
        return
    if not dry:
        if read_regular(item["path"], required=False) != item["raw"] or read_regular(item["backup"]) != item["saved"]:
            raise ValueError(f"{item['path']}: файл или резервная копия изменились после проверки")
        atomic_write(item["path"], item["saved"], item["backup"])
        os.unlink(item["backup"])
    print(f"  {'[dry] ' if dry else ''}revert {item['path']} из .stock-germes")


def copy_tree(src, dst, dry):
    n = 0
    for root, _, files in os.walk(src):
        for fn in files:
            s = os.path.join(root, fn)
            rel = os.path.relpath(s, src)
            d = os.path.join(dst, rel)
            if not dry:
                os.makedirs(os.path.dirname(d), exist_ok=True)
                shutil.copy2(s, d)
            print(("  [dry] " if dry else "  copy ") + rel)
            n += 1
    return n


def main():
    ap = argparse.ArgumentParser(description="Germes overlay over meshtastic-firmware tree")
    ap.add_argument("--fw", required=True, help="корень дерева прошивки (клон на теге v2.8.1)")
    ap.add_argument("--revert", action="store_true", help="откатить оверлей")
    ap.add_argument("--dry-run", action="store_true", help="только показать действия")
    ap.add_argument("--force", action="store_true", help="игнорировать несовпадение пина device-ui")
    ap.add_argument("--no-bootpatch", action="store_true", help="не трогать libdeps (boot-заливка)")
    ap.add_argument("--panel", choices=sorted(ENVS), default=None,
                    help="какая панель: 35 (3.5\"), 50 (5.0\"), 70 (7.0\"). "
                         "По умолчанию угадывается по env дерева сборки, иначе 70")
    ap.add_argument("--env", default="",
                    help="env Meshtastic, под которым собран/будет собран образ "
                         "(нужен для boot-патча; по умолчанию - из таблицы панели)")
    args = ap.parse_args()
    global ENV
    panel = args.panel
    if not panel:
        # Автоопределение: build.py собирает в .pio/build/<env>, и name env уже
        # содержит диагональ. Это защита от «собрал 3.5", а config.h легла от
        # 7.0"» - раньше оверлей по умолчанию всегда брал 70.
        build_dir = os.path.join(os.path.abspath(args.fw), ".pio", "build")
        if os.path.isdir(build_dir):
            for name in sorted(os.listdir(build_dir)):
                hit = detect_panel(name)
                if hit:
                    panel = hit
                    print(f"Панель определена по каталогу сборки: {name} -> {hit}")
                    break
        if not panel:
            panel = PANEL
            print(f"Панель не определена (нет .pio/build) - беру {PANEL} "
                  "(укажи --panel, если собираешь не 7.0\")")
    variant = VARIANTS[panel]
    ENV = args.env or ENVS[panel]
    ENVS[panel] = ENV
    print(f"Панель: CrowPanel Advance {panel[0]}.{panel[1]}\" (env {ENV})")

    fw = os.path.abspath(args.fw)
    if not os.path.isdir(os.path.join(fw, "src", "graphics")):
        sys.exit(f"ОШИБКА: {fw} не похоже на дерево прошивки (нет src/graphics)")

    germes_dst = os.path.join(fw, "src", "germes")
    tft_dst = os.path.join(fw, "src", "graphics", "tftSetup.cpp")
    tft_stock = tft_dst + ".stock"
    fs_header = os.path.join(fw, "src", "FSCommon.h")
    nodedb_cpp = os.path.join(fw, "src", "mesh", "NodeDB.cpp")

    if args.revert:
        # Отказ до любых изменений, если бекап повреждён или управляемый
        # исходник был изменён: чужую работу нельзя молча перезаписать.
        fs_item = prepare_managed(fs_header, FS_SHA256, FS_PATCHES, revert=True)
        nodedb_item = prepare_managed(nodedb_cpp, NODEDB_SHA256, NODEDB_PATCHES, revert=True)
        if os.path.isfile(tft_stock):
            if not args.dry_run:
                shutil.copy2(tft_stock, tft_dst)
                os.remove(tft_stock)
            print("  revert src/graphics/tftSetup.cpp из .stock")
        else:
            print("  нет tftSetup.cpp.stock - клей не откатываю")
        revert_managed(fs_item, args.dry_run)
        revert_managed(nodedb_item, args.dry_run)
        if os.path.isdir(germes_dst):
            if not args.dry_run:
                shutil.rmtree(germes_dst)
            print("  удалён src/germes")
        print("Готово. Boot-патч в .pio/libdeps НЕ откатывается (безвреден для стока).")
        return

    # Проверка пина device-ui: наши #ifdef заточены под апстрим f77bb70.
    ini = os.path.join(fw, "platformio.ini")
    try:
        with open(ini, encoding="utf-8") as f:
            ini_txt = f.read()
    except OSError:
        ini_txt = ""
    if DEVICEUI_PIN not in ini_txt:
        msg = (f"ВНИМАНИЕ: в {ini} нет пина device-ui {DEVICEUI_PIN[:7]} "
               f"(ожидалась прошивка {FW_PIN_TAG}). Порт заточен под этот апстрим.")
        if args.force:
            print(msg + " Продолжаю по --force.")
        else:
            sys.exit("ОШИБКА: " + msg + " Проверьте тег либо добавьте --force.")

    # Проверяем оба файла и обе резервные копии ДО любых изменений, в том
    # числе при --dry-run и --force. Неизвестная прошивка не получит неполный
    # защитный патч. Старый оверлей с FSBegin(false) и его бекапом допустим.
    fs_item = prepare_managed(fs_header, FS_SHA256, FS_PATCHES)
    nodedb_item = prepare_managed(nodedb_cpp, NODEDB_SHA256, NODEDB_PATCHES)
    for relative, digest in WRITE_DEPENDENCIES.items():
        dependency = os.path.join(fw, *relative.split("/"))
        text, _ = normalized_source(read_regular(dependency), dependency)
        if hashlib.sha256(text).hexdigest() != digest:
            raise ValueError(f"{dependency}: изменена зависимость безопасной записи")

    total = 0
    print("1) src/germes -> src/germes:")
    total += copy_tree(os.path.join(REPO, "src", "germes"), germes_dst, args.dry_run)
    print("2) fw/vendor -> src/germes (NodeStore):")
    total += copy_tree(os.path.join(REPO, "fw", "vendor"), germes_dst, args.dry_run)
    print(f"3) config.h (класс панели из {variant}):")
    if not args.dry_run:
        shutil.copy2(os.path.join(REPO, "variants", variant, "config.h"),
                     os.path.join(germes_dst, "config.h"))
    print("  copy config.h")
    total += 1
    print("4) вкус прошивки и профиль панели:")
    target_template = os.path.join(REPO, "fw", "germes_target_firmware.h")
    with open(target_template, encoding="utf-8") as f:
        target = f.read()
    marker = "// @GERMES_OVERLAY_PANEL@"
    if target.count(marker) != 1:
        sys.exit("ОШИБКА: в шаблоне germes_target_firmware.h нет единственного маркера панели")
    # Конфликт с чужим -D должен оборвать сборку, а не дать прошивку для
    # неправильной платы. Стоковые env Meshtastic эти флаги не задают.
    profile = (f"#if (defined(GERMES_PANEL_35) || defined(GERMES_PANEL_50) || "
               f"defined(GERMES_PANEL_70)) && !defined(GERMES_PANEL_{panel})\n"
               f"#error \"Гермес: панель оверлея {panel} не совпадает с флагом сборки\"\n"
               f"#endif\n#ifndef GERMES_PANEL_{panel}\n#define GERMES_PANEL_{panel}\n#endif")
    if not args.dry_run:
        with open(os.path.join(germes_dst, "germes_target.h"), "w", encoding="utf-8", newline="\n") as f:
            f.write(target.replace(marker, profile))
    print(f"  write germes_target.h (firmware, панель {panel})")
    total += 1
    print("5) клей tftSetup:")
    glue = os.path.join(REPO, "fw", "tftSetup_germes.cpp")
    need_backup = os.path.isfile(tft_dst) and not os.path.isfile(tft_stock)
    if need_backup and not args.dry_run:
        with open(tft_dst, "rb") as f:
            cur = f.read()
        with open(glue, "rb") as f:
            new = f.read()
        if cur != new:
            shutil.copy2(tft_dst, tft_stock)
            print("  backup tftSetup.cpp.stock")
        else:
            print("  клей уже на месте, бекап не нужен")
    elif os.path.isfile(tft_stock):
        print("  бекап .stock уже есть")
    if not args.dry_run:
        shutil.copy2(glue, tft_dst)
    print("  copy tftSetup.cpp (glue)")
    total += 1

    print("6) Безопасное монтирование файловой системы (FSCommon.h):")
    apply_managed(fs_item, args.dry_run)
    total += 1
    print("7) Без автоформата и с временной копией nodes.proto (NodeDB.cpp):")
    apply_managed(nodedb_item, args.dry_run)
    total += 1

    if not args.no_bootpatch:
        print("8) boot-заливка в установленном device-ui:")
        cands = glob.glob(os.path.join(fw, ".pio", "libdeps", ENV, "*", "include", "graphics",
                                       "driver", "LGFXDriver.h"))
        if not cands:
            print("  ПРОПУСК: libdeps не установлены. Сначала "
                  f"'pio pkg install -e {ENV}', затем повторить overlay.py.")
        for path in cands:
            with open(path, encoding="utf-8") as f:
                s = f.read()
            if BOOT_OLD in s:
                if not args.dry_run:
                    with open(path, "w", encoding="utf-8", newline="") as f:
                        f.write(s.replace(BOOT_OLD, BOOT_NEW))
                print(f"  patched {path}")
            else:
                print(f"  уже чёрный: {path}")

    print(f"Готово: {total} файлов. Дальше: pio run -e {ENV}")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as error:
        sys.exit(f"ОШИБКА: {error}")
