#!/usr/bin/env python3
"""Оверлей ПДА «Гермес» поверх дерева прошивки Meshtastic.

Копирование файлов + безопасный патч FSCommon.h - БЕЗ правок platformio.ini
и БЕЗ форка прошивки. Патч обратим: сохраняется FSCommon.h.stock-germes.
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
 7. Boot-заливка в установленном device-ui: зелёный -> чёрный (идемпотентно).

Использование (Windows, PowerShell, из клона прошивки на теге v2.8.1):
  pio pkg install -e elecrow-adv1-43-50-70-tft
  python C:\\path\\to\\ptp-germes\\fw\\overlay.py --fw . --panel 70
  pio run -e elecrow-adv1-43-50-70-tft

Откат: overlay.py --fw . --revert
"""
import argparse
import glob
import os
import shutil
import sys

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
    fs_stock = fs_header + ".stock-germes"

    if args.revert:
        if os.path.isfile(tft_stock):
            if not args.dry_run:
                shutil.copy2(tft_stock, tft_dst)
                os.remove(tft_stock)
            print("  revert src/graphics/tftSetup.cpp из .stock")
        else:
            print("  нет tftSetup.cpp.stock - клей не откатываю")
        if os.path.isfile(fs_stock):
            if not args.dry_run:
                shutil.copy2(fs_stock, fs_header)
                os.remove(fs_stock)
            print("  revert src/FSCommon.h из .stock-germes")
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

    # Проверить совместимость с зафиксированным тегом ДО копирования оверлея.
    try:
        with open(fs_header, "rb") as f:
            fs_text = f.read()
    except OSError as e:
        sys.exit(f"ОШИБКА: не найден {fs_header}: {e}")
    if FS_OLD not in fs_text and FS_SAFE not in fs_text:
        sys.exit("ОШИБКА: FSCommon.h изменён; не рискуем подменить логику ФС")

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
    if FS_OLD in fs_text:
        if not args.dry_run:
            if not os.path.isfile(fs_stock):
                shutil.copy2(fs_header, fs_stock)
            with open(fs_header, "wb") as f:
                f.write(fs_text.replace(FS_OLD, FS_SAFE))
        print("  patched FSBegin(false), сохранён оригинал .stock-germes")
    else:
        print("  уже безопасно (FSBegin(false))")
    total += 1

    if not args.no_bootpatch:
        print("7) boot-заливка в установленном device-ui:")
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
    main()
