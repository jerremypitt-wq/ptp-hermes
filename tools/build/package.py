#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""ZIP-пакет Horizon OS в 1 команду (шаг 2 из 2, после build.py).

Запуск из корня репозитория (каталог не важен):
  py -3.13 tools\\build\\package.py
  py -3.13 tools\\build\\package.py --out horizon-os-1.7.0-dio --flash-mode dio
или двойным кликом: package.bat

Имя пакета по умолчанию - horizon-os-<версия из исходников>. Тонкая обёртка
над tools/flasher/make_package.py с зафиксированными путями.
"""
import argparse
import importlib.util
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
FLASHER_DIR = os.path.abspath(os.path.join(HERE, "..", "flasher"))


def load_build_mod():
    spec = importlib.util.spec_from_file_location(
        "hzbuild", os.path.join(HERE, "build.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def main(argv=None, root=None):
    ap = argparse.ArgumentParser(description="ZIP-пакет прошивки (шаг 2 из 2).")
    ap.add_argument("panel_short", nargs="?", choices=["35", "50"],
                    help="краткая форма выбора панели: 35 или 50")
    ap.add_argument("--panel", choices=["35", "50"], default=None,
                    help='под какую плату пакет: 35 (3.5"), 50 (5.0"). По умолчанию - из --env или GERMES_ENV')
    ap.add_argument("--env", default=None,
                    help="env PlatformIO напрямую (альтернатива --panel)")
    ap.add_argument("--all", action="store_true",
                    help="упаковать ВСЕ собранные панели (пропускает несобранные)")
    ap.add_argument("--out", default="",
                    help="каталог/имя пакета (по умолчанию horizon-os-<версия>-<NN>in)")
    ap.add_argument("--name", default="", help="имя пакета в манифесте")
    ap.add_argument("--flash-mode", default="", help="оверрайд режима SPI flash")
    ap.add_argument("--flash-freq", default="", help="оверрайд частоты SPI flash")
    ap.add_argument("--flash-size", default="", help="оверрайд размера flash")
    ap.add_argument("--boot-app0", default="", help="реальный boot_app0.bin из фреймворка")
    ap.add_argument("--force", action="store_true", help="перезаписать каталог пакета")
    ap.add_argument("--no-zip", action="store_true", help="не делать ZIP (только папка)")
    ap.add_argument("--no-fs", action="store_true",
                    help="пакет только прошивки, без старого или нового образа ФС")
    ap.add_argument("--unique", action="store_true",
                    help="не перезаписывать прежние пакеты: добавить -2, -3 и т.д.")
    args = ap.parse_args(argv)
    if args.panel_short:
        if args.panel or args.env or args.all:
            print("ОШИБКА: краткая форма несовместима с --panel/--env/--all")
            return 1
        args.panel = args.panel_short
    if args.unique and (args.out or args.force):
        print("ОШИБКА: --unique несовместим с --out/--force")
        return 1

    hzbuild = load_build_mod()
    root = root or hzbuild.root_of_repo()
    try:
        os.chdir(root)
    except OSError:
        print(f"ОШИБКА: нет каталога {root}")
        return 1
    print(f"Корень репозитория: {root}")

    ver = hzbuild.read_version(root)

    # Какие панели упаковывать. Каждая диагональ - СВОЙ ZIP: образ 3.5" не
    # встанет на 7" (SPI против RGB), и наоборот. Поэтому имя пакета и
    # манифест всегда содержат диагональ, а не только версию.
    if args.all:
        panels = [p for p in hzbuild.PANEL_ORDER
                  if os.path.isdir(os.path.join(
                      root, hzbuild.FW_DIR_NAME, ".pio", "build", hzbuild.ENVS[p]))]
        if not panels:
            print("ОШИБКА: не собрана ни одна панель.\n"
                  "Что делать: сначала шаг 1 - py -3.13 tools\\build\\build.py --all")
            return 1
        skipped = [p for p in hzbuild.PANEL_ORDER if p not in panels]
        if skipped:
            print("Пропускаю несобранные панели: " + ", ".join(skipped) + ".")
    elif args.panel:
        panels = [args.panel]
    elif args.env:
        panel = hzbuild.panel_of_env(args.env)
        if panel is None:
            print("ОШИБКА: env не относится к активным панелям 3.5\"/5.0\"; 7.0\" временно отключена.")
            return 1
        panels = [panel]
    else:
        env = os.environ.get("GERMES_ENV") or hzbuild.ENV
        panel = hzbuild.panel_of_env(env)
        if panel is None:
            print("ОШИБКА: GERMES_ENV не относится к активным панелям 3.5\"/5.0\"; 7.0\" временно отключена.")
            return 1
        panels = [panel]

    if len(panels) > 1 and args.out:
        print("ОШИБКА: --out с --all несовместим (у каждого пакета своё имя)")
        return 1

    codes = []
    for panel in panels:
        codes.append(package_one(args, hzbuild, root, ver, panel))
    if len(panels) > 1:
        print()
        for panel, code in zip(panels, codes):
            print(f"  {panel}: {'ок' if code == 0 else 'ОШИБКА'}")
    return 0 if all(c == 0 for c in codes) else 1


def reserve_unique_output(base):
    """Занять свободное имя, не заменяя ни папку, ни существующий ZIP."""
    index = 1
    while True:
        out = base if index == 1 else f"{base}-{index}"
        if not os.path.lexists(out + ".zip"):
            try:
                # mkdir атомарно резервирует папку при одновременных сборках.
                os.mkdir(out)
                return out
            except FileExistsError:
                pass
        index += 1


def package_one(args, hzbuild, root, ver, panel):
    """Собрать один ZIP под одну диагональ. 0 - успех."""
    env = hzbuild.ENVS[panel]
    suffix = f"{panel}in"  # 35 -> 35in, чтобы имя читалось как «3.5 дюйма»
    if args.no_fs:
        suffix += "-no-fs"
    if args.out:
        out = args.out
    elif ver:
        out = f"horizon-os-{ver}-{suffix}"
    else:
        print("ОШИБКА: версию из исходников не прочитать - укажи имя явно: "
              "package.py --out horizon-os-X.Y.Z")
        return 1

    build = os.path.join(root, hzbuild.FW_DIR_NAME, ".pio", "build", env)
    if not os.path.isdir(build):
        print(f"ОШИБКА: нет каталога сборки: {build}\n"
              f"Что делать: сначала шаг 1 - py -3.13 tools\\build\\build.py --panel {panel}")
        return 1
    print(f"\n== Плата {panel}: {hzbuild.PANEL_NAMES[panel]} ==")
    if args.no_fs:
        print("Пакет без образа ФС: только обновление без полного стирания.")
    if args.unique:
        try:
            out = reserve_unique_output(out)
        except OSError as e:
            print(f"ОШИБКА: не удалось выбрать имя пакета: {e}")
            return 1

    if FLASHER_DIR not in sys.path:
        sys.path.insert(0, FLASHER_DIR)
    import make_package as mp  # noqa: E402
    mk = ["--build", build, "--out", out, "--panel", panel]
    if not args.no_zip:
        mk.append("--zip")
    if args.no_fs:
        mk.append("--no-fs")
    for k in ("name", "flash-mode", "flash-freq", "flash-size", "boot-app0", "force"):
        v = getattr(args, k.replace("-", "_"))
        if v is True:
            mk.append(f"--{k}")
        elif v:
            mk += [f"--{k}", v]
    code = mp.main(mk)
    if code != 0:
        if args.unique:
            try:
                os.rmdir(out)  # убрать только пустую зарезервированную папку
            except OSError:
                pass
        return code
    try:
        with open(os.path.join(out, "flash.json"), encoding="utf-8") as f:
            fw = json.load(f).get("fw_version") or "unknown"
    except OSError:
        fw = "unknown"
    if fw == "unknown":
        print("ПРЕДУПРЕЖДЕНИЕ: версия прошивки в пакете неизвестна "
              "(бинарь собран не через build.bat?). Если исходники менялись "
              "после сборки - сначала шаг 1, иначе упакуется и прошьётся старье.")
    elif ver is None:
        print(f"В пакете прошивка v{fw} (исходники не прочитать - сравнить не с чем).")
    elif fw != ver:
        print(f"ОШИБКА: исходники v{ver}, а бинарь собран из v{fw} - пакет врёт.")
        print("Что делать: запусти шаг 1 (build.py), затем повтори упаковку.")
        if not args.no_zip:
            try:
                os.remove(out + ".zip")
                print("Врущий ZIP удалён, чтобы его случайно не прошили.")
            except OSError:
                pass
        return 1
    else:
        print(f"Версии совпали: прошивка v{fw}. Пакет честный.")
    if not args.no_zip:
        print("Дальше: HorizonServiceCenter.exe (поле) или "
              f"{sys.executable} tools\\flasher\\flasher_gui.py (исходники).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
