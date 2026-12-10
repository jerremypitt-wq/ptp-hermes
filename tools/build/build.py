#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Сборка прошивки Горизонта в 1 команду (шаг 1 из 2).

Запуск из корня репозитория (каталог не важен - скрипт сам встанет в корень):
  py -3.13 tools\\build\\build.py --choose --package
или двойным кликом: build.bat (меню выбора и автоматическая упаковка).

Делает по порядку: проверка Python -> PlatformIO (ставит сам) -> дерево
firmware-hz (клонирует сам) -> пакеты PIO -> оверлей (применяет сам) ->
сборка -> buildfs -> контроль выхлопа. С --package затем запускает
упаковку tools/build/package.py; без него шаг 2 выполняется отдельно.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FLASHER_DIR = os.path.abspath(os.path.join(HERE, "..", "flasher"))

FW_DIR_NAME = "firmware-hz"
# В работе сейчас только 3.5" и 5.0". 7.0" временно исключена из
# сборщика, меню и CI до появления тестового устройства.
ENVS = {
    "35": "elecrow-adv-35-horizon",
    "50": "elecrow-adv-50-horizon",
}
# Образ под каждую диагональ собирается ОТДЕЛЬНО: внутри env разница в
# -D HORIZON_PANEL_* и -I variants/..., плюс свой config.h в оверлее.
# Прошить 5"-образ на 7" нельзя - получится «чужой» тач/подсветка.
PANEL_NAMES = {
    "35": '3.5" (480x320, SPI ILI9488)',
    "50": '5.0" (800x480, RGB)',
}
# Порядок сборки в режиме --all: от младшей панели к старшей.
PANEL_ORDER = ("35", "50")
ENV = os.environ.get("HORIZON_ENV") or ENVS["35"]


def panel_of_env(env):
    """Диагональ по env PlatformIO (обратная операция к ENVS)."""
    for key, name in ENVS.items():
        if name == env:
            return key
    return None
FW_TAG = "v2.8.1.8e6a88d"
FW_URL = "https://github.com/meshtastic/firmware"
# Точный пин: этим ядром собрана рабочая 1.7.4 (build+buildfs+прошивка+загрузка).
# ensure_platformio ставит только если PIO нет вообще - существующие машины
# не трогаем, пин работает только для свежих установок.
PIO_SPEC = "platformio==6.1.19"
MIN_PY = (3, 10)
MAX_PY = (3, 14)  # 3.15+: зависимости PIO под него не проверены


class Fail(Exception):
    """Пользовательская ошибка: текст уже содержит что делать."""


def root_of_repo():
    return os.path.abspath(os.path.join(HERE, "..", ".."))


def python_ok(v):
    return (MIN_PY <= (v[0], v[1]) <= MAX_PY)


def check_python():
    v = sys.version_info
    if python_ok(v):
        print(f"Python: {v[0]}.{v[1]}.{v[2]} ({sys.executable}) - подходит.")
        return
    raise Fail(
        f"Python {v[0]}.{v[1]} не подходит (нужен {MIN_PY[0]}.{MIN_PY[1]}-"
        f"{MAX_PY[0]}.{MAX_PY[1]}, лучше 3.13).\n"
        "Что делать: поставь Python 3.13 (python.org/downloads, "
        "\"Windows installer (64-bit)\") и запусти: py -3.13 tools\\build\\build.py"
    )


def run_stream(cmd, cwd):
    """Запустить с живым выводом в консоль. Вернуть код возврата."""
    print(f"$ {' '.join(cmd)}")
    try:
        p = subprocess.run(cmd, cwd=cwd)
    except FileNotFoundError:
        raise Fail(f"не найдена программа: {cmd[0]}")
    return p.returncode


def run_capture(cmd, cwd=None):
    try:
        p = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True,
                           encoding="utf-8", errors="replace")
    except FileNotFoundError:
        return 127, ""
    return p.returncode, (p.stdout or "") + (p.stderr or "")


def ensure_platformio(py):
    code, out = run_capture([py, "-m", "platformio", "--version"])
    if code == 0:
        ver = out.strip().splitlines()[0] if out.strip() else "?"
        print(f"PlatformIO: {ver} - уже стоит.")
        return
    print(f"PlatformIO не найден - ставлю ({PIO_SPEC})...")
    code = run_stream([py, "-m", "pip", "install", PIO_SPEC], None)
    if code != 0:
        raise Fail("pip не смог поставить PlatformIO (нет интернета? VPN мешает?).\n"
                   "Что делать: выключи VPN и повтори команду.")
    code, out = run_capture([py, "-m", "platformio", "--version"])
    if code != 0:
        raise Fail("PlatformIO поставился, но не запускается. Пришли вывод целиком.")
    print(f"PlatformIO: {out.strip().splitlines()[0]} - поставлен.")


def ensure_tree(root):
    fw = os.path.join(root, FW_DIR_NAME)
    ini = os.path.join(fw, "platformio.ini")
    variant = os.path.join(fw, "variants", "esp32s3", "elecrow_panel", "platformio.ini")
    if os.path.isfile(ini) and os.path.isfile(variant):
        print(f"Дерево прошивки: {fw} - на месте.")
        return fw
    if os.path.exists(fw):
        raise Fail(f"Каталог {fw} есть, но это не дерево Meshtastic "
                   "(нет platformio.ini/variants).\n"
                   "Что делать: переименуй/удали его и повтори - дерево склонируется само.")
    print(f"Дерева прошивки нет - клонирую {FW_URL} ({FW_TAG})...")
    code, _ = run_capture(["git", "--version"])
    if code != 0:
        raise Fail("Нет git, а дерево прошивки надо склонировать.\n"
                   "Что делать: поставь Git (git-scm.com) и повтори.")
    code = run_stream(["git", "clone", "--branch", FW_TAG, "--depth", "1", FW_URL, fw], root)
    if code != 0 or not os.path.isfile(variant):
        raise Fail("Не смог склонировать дерево прошивки (сеть? VPN?).\n"
                   "Что делать: выключи VPN и повтори команду.")
    print("Дерево прошивки склонировано.")
    return fw


def overlay_ok(fw):
    h = os.path.join(fw, "src", "horizon", "horizon_target.h")
    try:
        with open(h, encoding="utf-8", errors="replace") as f:
            return "HORIZON_PACKET_LINK" in f.read()
    except OSError:
        return False


MESH_ENV = {
    "35": "elecrow-adv-35-tft",
    "50": "elecrow-adv1-43-50-70-tft",
}
# Отпечатки class-имени панели из variants/*/config.h: страховка от того, что
# в дерево прошивки легла не та плата (дороже всего это стоит на 3.5", где
# вместо RGB-панели собирается SPI и образ просто не загрузится корректно).
PANEL_MARK = {
    "35": "LGFX_ELECROW_ADV_35",
    "50": "LGFX_ELECROW_ADV_50",
}


def check_overlay_panel(fw, panel):
    """Убедиться, что в src/horizon/config.h лежит класс нужной панели."""
    path = os.path.join(fw, "src", "horizon", "config.h")
    want = PANEL_MARK[panel]
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            text = f.read()
    except OSError as e:
        raise Fail(f"оверлей не положил config.h панели {panel}: {e}")
    if want not in text:
        others = [m for p, m in PANEL_MARK.items() if p != panel and m in text]
        raise Fail(
            f"в оверлее config.h НЕ от панели {panel} (нет {want}"
            + (f", зато есть {others[0]}" if others else "") + ").\n"
            "Что делать: удали ../firmware-hz/src/horizon и повтори сборку.")
    print(f"Панель в оверлее: {panel} ({want}).")


def ensure_firmware_envs(root, fw):
    """Установить управляемые env до вызова PlatformIO, не перезаписывая чужой файл."""
    source = os.path.join(root, "fw", "horizon_envs.ini")
    target = os.path.join(fw, "variants", "esp32s3", "horizon.ini")
    marker = b"; Managed by ptp-hermes build.py."
    try:
        with open(source, "rb") as f:
            new = f.read()
        if not new.startswith(marker):
            raise Fail("шаблон fw/horizon_envs.ini не помечен как управляемый")
        if os.path.islink(target):
            raise Fail(f"отказ перезаписать символьную ссылку: {target}")
        if os.path.exists(target):
            with open(target, "rb") as f:
                old = f.read()
            if not old.startswith(marker):
                raise Fail(f"отказ перезаписать чужой файл: {target}")
            if old == new:
                return
        os.makedirs(os.path.dirname(target), exist_ok=True)
        fd, staged = tempfile.mkstemp(prefix=".horizon-env-", suffix=".tmp", dir=os.path.dirname(target))
        try:
            with os.fdopen(fd, "wb") as f:
                f.write(new)
            os.replace(staged, target)
        finally:
            if os.path.exists(staged):
                os.unlink(staged)
    except OSError as e:
        raise Fail(f"не удалось установить окружения PlatformIO: {e}") from e
    print(f"Окружения Горизонта установлены: {target}")


def ensure_overlay(root, fw, py, env=None):
    env = env or ENV
    ensure_firmware_envs(root, fw)
    code = run_stream([py, "-m", "platformio", "pkg", "install", "-e", env], fw)
    if code != 0:
        raise Fail("pio pkg install не удался. Причина указана выше, VPN не предполагается.\n"
                   "Если ошибка: uv installation via pip / Failed to install Python dependencies into penv,\n"
                   "восстановите только Python-окружение (старое сохранится):\n"
                   "  py -3.13 tools\\build\\repair_pio.py --recreate\n"
                   "Запускайте из корня репозитория, закрыв другие сборки и мониторы порта.\n"
                   "Если восстановление не удалось, пришлите полный вывод pip.")
    # Оверлей - ВСЕГДА заново: пропуск при «на месте» замораживал исходники
    # Горизонта в firmware-hz на первой применённой версии (эпоха 1.7.0) -
    # компилятор не видел правки 1.7.1+. overlay.py идемпотентен
    # (перекопирование + бекап tftSetup только в первый раз), повтор безопасен.
    print("Синхронизирую оверлей Горизонта (fw/overlay.py)...")
    ov = os.path.join(root, "fw", "overlay.py")
    # Панель передаём ЯВНО. Раньше оверлей звался без --panel и по умолчанию
    # брал 7.0": при сборке 3.5"/5" в дерево ложился config.h от 7.0", и
    # #include "config.h" в HorizonDisplay.cpp подхватывал его раньше
    # -I variants/... То есть образ собирался с чужой панелью.
    panel = panel_of_env(env)
    cmd = [py, ov, "--fw", fw]
    if panel:
        # libdeps находится именно под custom env, который будет собираться;
        # патчить зависимости базового env недостаточно.
        cmd += ["--panel", panel, "--env", env]
    code = run_stream(cmd, root)
    if code != 0 or not overlay_ok(fw):
        raise Fail("Оверлей не применился. Пришли вывод целиком.")
    if panel:
        check_overlay_panel(fw, panel)
    print("Оверлей синхронен (HORIZON_PACKET_LINK).")


# Only files generated by the map packer may be removed from a reused build tree.
GENERATED_MAP = re.compile(r"(?:map(?:[1-9][0-9]{0,2})?(?:_preview)?\.rgb565|tabs\.csv|pois\.csv)\Z")


def ensure_pillow(py):
    """Pillow для конвертера карты (перекод JPG->RGB565). Ставит, если нет."""
    code, _ = run_capture([py, "-c", "import PIL"])
    if code == 0:
        return
    print("Pillow не найден - ставлю (pip install pillow)...")
    code = run_stream([py, "-m", "pip", "install", "pillow"], None)
    if code != 0:
        raise Fail("pip не смог поставить Pillow (нет интернета? VPN мешает?).\n"
                   "Что делать: выключи VPN и повтори команду.")


def ensure_gamepack(root, fw, panel=None, source=None):
    """Сконвертировать map.jpg/pois.txt или maps.json в data/gmmap до buildfs.

    Временный каталог не даёт неудачной конвертации испортить прежний набор.
    Устаревшие сгенерированные карты удаляются только из локального дерева
    buildfs; my/net/del и другие посторонние файлы не трогаются.
    """
    data = os.path.join(fw, "data")
    out = os.path.join(data, "gmmap")
    if source is None:
        os.makedirs(data, exist_ok=True)
        if os.path.isdir(out):
            for name in os.listdir(out):
                path = os.path.join(out, name)
                if GENERATED_MAP.fullmatch(name) and os.path.isfile(path):
                    os.unlink(path)
        return
    game = os.path.abspath(os.path.join(root, source))
    if not (os.path.isfile(os.path.join(game, "maps.json")) or
            os.path.isfile(os.path.join(game, "map.jpg"))):
        raise Fail(f"Нет игрового пакета: {game} (нужны maps.json или map.jpg + pois.txt).")
    tool = os.path.join(HERE, "poi_pack.py")
    try:
        with tempfile.TemporaryDirectory(prefix="gm-build-maps-") as stage:
            cmd = [sys.executable, tool, "--game", game, "--out", stage]
            if panel:
                cmd += ["--panel", panel]
            if run_stream(cmd, root) != 0:
                raise Fail("Конвертер игрового пакета упал (красное выше - причина).")
            os.makedirs(out, exist_ok=True)
            new_names = set(os.listdir(stage))
            for name in os.listdir(out):
                path = os.path.join(out, name)
                if GENERATED_MAP.fullmatch(name) and name not in new_names and os.path.isfile(path):
                    os.unlink(path)
            for name in sorted(new_names):
                shutil.copyfile(os.path.join(stage, name), os.path.join(out, name))
    except OSError as e:
        raise Fail(f"Не удалось подготовить карту для buildfs: {e}") from e


def pio_build(fw, py, env=None, with_fs=True):
    env = env or ENV
    code = run_stream([py, "-m", "platformio", "run", "-e", env], fw)
    if code != 0:
        raise Fail("Сборка не удалась (красное выше - причина).\n"
                   "Что делать: если там про сеть - выключи VPN и повтори; "
                   "иначе пришли хвост вывода.")
    print(f"Сборка приложения [{env}]: УСПЕХ.")
    if not with_fs:
        return
    code = run_stream([py, "-m", "platformio", "run", "-e", env, "-t", "buildfs"], fw)
    if code != 0:
        raise Fail("Сборка файловой системы (buildfs) не удалась. Пришли хвост вывода.")
    print(f"Сборка файловой системы [{env}]: УСПЕХ.")


def verify_outputs(root, env=None, with_fs=True):
    env = env or ENV
    if FLASHER_DIR not in sys.path:
        sys.path.insert(0, FLASHER_DIR)
    import make_package as mp  # noqa: E402
    build = os.path.join(root, FW_DIR_NAME, ".pio", "build", env)
    need = [("firmware.bin", ["firmware-*.bin"]),
            ("bootloader.bin", []),
            ("partitions.bin", [])]
    if with_fs:
        need.append(("littlefs.bin", ["littlefs-*.bin"]))
    rows, missing = [], []
    for canonical, patterns in need:
        found = mp.resolve_build_file(build, canonical, patterns)
        if found is None:
            missing.append(canonical)
            continue
        sz = os.path.getsize(os.path.join(build, found))
        if sz <= 0:
            missing.append(f"{canonical} (пустой)")
            continue
        rows.append((canonical, found, sz))
    if missing:
        raise Fail("В сборке нет файлов: " + ", ".join(missing) + "\n"
                   "Что делать: повтори сборку; если повторяется - пришли вывод.")
    print("Выхлоп сборки:")
    for canonical, found, sz in rows:
        extra = "" if found == canonical else f" (как {found})"
        print(f"  {canonical} ({sz} Б){extra}")
    return rows


STAMP_FILE = "hz_fw_version.txt"


def stamp_version(root, ver, env=None):
    """Записать версию исходников в каталог сборки (package.py сверит со штампом).

    Штамп - единственная связь «бинарь <-> исходники»: package.py называет ZIP
    по версии ИСХОДНИКОВ, а бинарь может быть старше (забыли шаг 1).
    """
    if not ver:
        print("ПРЕДУПРЕЖДЕНИЕ: версию из исходников не прочитать - штамп не записан.")
        return
    build = os.path.join(root, FW_DIR_NAME, ".pio", "build", env or ENV)
    try:
        with open(os.path.join(build, STAMP_FILE), "w", encoding="utf-8") as f:
            f.write(ver + "\n")
    except OSError as e:
        print(f"ПРЕДУПРЕЖДЕНИЕ: штамп версии не записан: {e}")
        return
    print(f"Штамп версии сборки: {ver}.")


def _version_in(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            m = re.search(r'kFirmwareVersion\s*=\s*"([^"]+)"', f.read())
    except OSError:
        return None
    return m.group(1) if m else None


def read_overlay_version(fw):
    """Версия Горизонта в ОВЕРЛЕЕ (то, что реально увидит компилятор).

    Штамп сборки берётся отсюда, а не из корня репозитория: иначе рассинхрон
    оверлея даст «честный» пакет со старьём внутри. None если не нашли.
    """
    return _version_in(os.path.join(fw, "src", "horizon", "HorizonStrings.h"))


def read_version(root):
    """Версия Горизонта из исходников (для имени пакета). None если не нашли."""
    return _version_in(os.path.join(root, "src", "horizon", "HorizonStrings.h"))


def build_one(root, fw, py, panel, with_fs=True):
    """Собрать образ ОДНОЙ диагонали. Панель задаётся явно, не глобалом."""
    global ENV
    ENV = ENVS[panel]
    print("\n" + "=" * 70)
    print(f"Плата {panel}: {PANEL_NAMES[panel]}")
    print(f"env PlatformIO: {ENV}")
    print("=" * 70)
    os.chdir(root)
    ensure_overlay(root, fw, py, ENV)
    pio_build(fw, py, ENV, with_fs=with_fs)
    verify_outputs(root, ENV, with_fs=with_fs)
    repo_ver = read_version(root)
    over_ver = read_overlay_version(fw)
    if over_ver and repo_ver and over_ver != repo_ver:
        raise Fail(f"оверлей v{over_ver}, а исходники v{repo_ver} - "
                   "скомпилировалось не то. Пришли вывод целиком.")
    stamp_version(root, over_ver or repo_ver, ENV)
    return ENV


def choose_panel():
    """Запросить явный выбор до скачивания зависимостей и запуска сборки."""
    print("\nКакую прошивку Горизонта собрать?")
    choices = {str(number): panel for number, panel in enumerate(PANEL_ORDER, 1)}
    for number, panel in choices.items():
        print(f"  {number} - {PANEL_NAMES[panel]}")
    all_number = str(len(choices) + 1)
    print(f'  {all_number} - обе панели (3.5", 5.0")')
    choices[all_number] = "all"
    print("  0 - отмена")
    allowed = ", ".join(choices)
    while True:
        try:
            choice = input(f"Выберите {allowed} или 0: ").strip()
        except (EOFError, KeyboardInterrupt):
            print("\nВыбор отменён. Сборка не запущена.")
            return None
        if choice == "0":
            print("Выбор отменён. Сборка не запущена.")
            return None
        if choice in choices:
            selected = choices[choice]
            description = "обе активные панели" if selected == "all" else PANEL_NAMES[selected]
            print(f"Выбрано: {description}.")
            return selected
        print(f"Неверный выбор. Введите {allowed} или 0.")


def main(argv=None, root=None):
    global ENV
    ap = argparse.ArgumentParser(
        description="Сборка прошивки ПТК «Горизонт» (шаг 1 из 2).",
        epilog="Примеры: build.py --choose | build.py --panel 35 | "
               "build.py --all | build.py 50 --no-fs")
    ap.add_argument("panel_short", nargs="?", choices=list(PANEL_ORDER),
                    help="краткая форма выбора панели: 35 или 50")
    ap.add_argument("--env", choices=sorted(ENVS.values()),
                    help="env PlatformIO напрямую (альтернатива --panel)")
    ap.add_argument("--panel", choices=list(PANEL_ORDER),
                    help='какая плата: 35 (3.5" SPI) или 50 (5.0" RGB)')
    ap.add_argument("--all", action="store_true",
                    help="собрать обе поддерживаемые прошивки подряд (3.5\", 5.0\")")
    ap.add_argument("--choose", action="store_true",
                    help="спросить панель, если она не задана (как build.bat)")
    ap.add_argument("--package", action="store_true",
                    help="после успешной сборки автоматически создать ZIP (как build.bat)")
    ap.add_argument("--no-fs", action="store_true",
                    help="не собирать и не конвертировать образ файловой системы")
    ap.add_argument("--game", help="явный игровой пакет для образа ФС (по умолчанию без карты)")
    args = ap.parse_args(argv)
    if args.panel_short:
        if args.panel or args.env or args.all:
            print("ОШИБКА: краткая форма несовместима с --panel/--env/--all")
            return 1
        args.panel = args.panel_short
    if args.all and (args.panel or args.env):
        print("ОШИБКА: --all несовместим с --panel/--env")
        return 1
    if args.choose and not (args.panel or args.env or args.all):
        selected = choose_panel()
        if selected is None:
            return 1
        if selected == "all":
            args.all = True
        else:
            args.panel = selected

    # Какие панели собирать; обзор карты подготавливается для каждой отдельно.
    if args.all:
        panels = list(PANEL_ORDER)
    elif args.panel:
        panels = [args.panel]
    elif args.env:
        panels = [panel_of_env(args.env)]
    else:
        default_panel = panel_of_env(ENV)
        if default_panel is None:
            print("ОШИБКА: HORIZON_ENV должен указывать на поддерживаемую панель 3.5 или 5.0. 7.0 временно отключена.")
            return 1
        panels = [default_panel]

    root = root or root_of_repo()
    print(f"Корень репозитория: {root}")
    try:
        check_python()
        ensure_platformio(sys.executable)
        fw = ensure_tree(root)
        if not args.no_fs:
            ensure_pillow(sys.executable)
        done = []
        for panel in panels:
            # В обзорах разные размеры (480x320 или 800x480), поэтому каждый
            # env получает свой собственный buildfs после конвертации.
            if not args.no_fs:
                ensure_gamepack(root, fw, panel, source=args.game)
            done.append(build_one(root, fw, sys.executable, panel, not args.no_fs))
    except Fail as e:
        print(f"\nОШИБКА: {e}")
        return 1
    except KeyboardInterrupt:
        print("\nПрервано пользователем.")
        return 1
    ver = read_version(root) or "?"
    print(f"\nШАГ 1 ГОТОВ. Версия Горизонта в исходниках: {ver}.")
    for env in done:
        print(f"  собран образ: {FW_DIR_NAME}/.pio/build/{env}")
    package_args = [["--panel", panel] for panel in panels]
    if args.no_fs:
        # Старый littlefs.bin может остаться в build-каталоге: не упаковывать
        # его в новый ZIP, если при этой сборке ФС не создавалась.
        for item in package_args:
            item.append("--no-fs")
        print("ВНИМАНИЕ: --no-fs не обновляет образ ФС. Пакет будет без ФС "
              "и не подходит для полного стирания или первой записи.")
    if not args.package:
        print("Шаг 2 (ZIP-пакет):")
        for manual_args in package_args:
            args_text = " ".join(manual_args)
            print(f"  package.bat {args_text}")
            print("  Либо tools\\build\\package.py " + args_text)
        return 0

    print("\nШАГ 2: автоматическая упаковка выбранных панелей в ZIP...", flush=True)
    # Упаковываем каждую явно: --all в package.py также видит старые
    # 7-дюймовые артефакты и не должен случайно включать их в новый комплект.
    for panel in panels:
        command = [sys.executable, os.path.join(HERE, "package.py"),
                   "--panel", panel, "--unique"]
        if args.no_fs:
            command.append("--no-fs")
        try:
            code = run_stream(command, cwd=root)
        except (Fail, OSError) as e:
            print(f"\nОШИБКА: не удалось запустить упаковку панели {panel}: {e}")
            return 1
        except KeyboardInterrupt:
            print("\nУпаковка прервана пользователем. Сборка прошивки сохранена.")
            return 1
        if code != 0:
            print(f"\nОШИБКА: прошивка собрана, но упаковка панели {panel} "
                  "не удалась. Исправь причину и повтори упаковку.")
            return 1
    print("\nСБОРКА И УПАКОВКА ГОТОВЫ.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
