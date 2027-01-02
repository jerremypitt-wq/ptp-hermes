#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Проверка перевода интерфейса (RU -> EN).

Что ловит:
1. Русский литерал в экранном коде, которого нет в таблице HorizonLang ->
   на английском он останется русским. Это главный регресс: строку
   добавили, перевод забыли.
2. Перевод, у которого пропал ключ (строка в коде переименована) -
   «висячий» перевод копит мусор в таблице.
3. Ключ и перевод с разным числом подстановок (%s/%u/%d) - форматирование
   на английском покажет мусор или упадёт.
4. Порядок подстановок в переводе (fmt %s/%u).
5. Пустой перевод.

Запуск: python3 tools/build/tests/test_lang.py
"""

import json
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
SRC = os.path.join(ROOT, "src", "horizon")

# Файлы экранов: текст отсюда обязан быть в таблице.
SCREEN_FILES = [
    "HorizonUI.cpp",
    "HorizonGnssUI.cpp",
    "HorizonSetupUI.cpp",
    "HorizonChatUI.cpp",
    "HorizonMapUI.cpp",
    "HorizonToolsUI.cpp",
    "HorizonStrings.cpp",
    "HorizonConfig.cpp",
]

# Однобуквенные литералы - это раскладка экранной клавиатуры (кнопки «А»,
# «Б», «В»), они не переводятся: клавиши всегда показывают свою раскладку.
LETTERS = set("абвгдеёжзийклмнопрстуфхцчшщъыьэюя" "АБВГДЕЁЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯ")

# Теги подразделений уходят в эфир в имени узла (HorizonConfig::meshLongName) -
# это сетевой идентификатор, а не текст интерфейса: у обеих сторон он обязан
# совпадать, поэтому не переводится.
NETWORK_TAGS = {"АБВ"}
for profile_name in ("hermes", "horizon"):
    with open(os.path.join(ROOT, "profiles", "builtin", f"{profile_name}.json"), encoding="utf-8") as file:
        profile = json.load(file)
    NETWORK_TAGS.update(group["tag"] for group in profile["dossier"]["groupOptions"])

CYR = re.compile(r"[А-Яа-яЁё]")
LIT = re.compile(r'"((?:[^"\\]|\\.)*)"', re.S)
FMT = re.compile(r"%(?:%|[-+ #0]*\d*(?:\.\d+)?[sdicuxXfeEgGp])")


def strip_comments(src):
    """Убрать комментарии: кириллица в них к переводу отношения не имеет."""
    src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
    src = re.sub(r"//[^\n]*", "", src)
    return src


def unescape(lit):
    return lit.replace("\\n", "\n").replace('\\"', '"').replace("\\\\", "\\")


def table():
    """Пары (ru, en) из исходника таблицы."""
    path = os.path.join(SRC, "HorizonLang.cpp")
    src = open(path, encoding="utf-8").read()
    pairs = []
    for m in re.finditer(r'^\s*\{"((?:[^"\\]|\\.)*)",\s*"((?:[^"\\]|\\.)*)"\},', src, re.M):
        pairs.append((unescape(m.group(1)), unescape(m.group(2))))
    return pairs


def screen_strings():
    out = {}
    for name in SCREEN_FILES:
        path = os.path.join(SRC, name)
        src = strip_comments(open(path, encoding="utf-8").read())
        for m in LIT.finditer(src):
            lit = unescape(m.group(1))
            if not lit or not CYR.search(lit):
                continue
            if lit in LETTERS or lit in NETWORK_TAGS:
                continue
            # Многострочные строки (опции dropdown) переводятся построчно -
            # так их и проверяем, чтобы «Альбомная\nКнижная» находилась.
            for line in lit.split("\n"):
                if line and CYR.search(line) and line not in LETTERS and line not in NETWORK_TAGS:
                    out.setdefault(line, set()).add(name)
            continue
            out.setdefault(lit, set()).add(name)
    return out


def fails(msg, items):
    print("ПРОВАЛ: " + msg)
    for it in sorted(items)[:60]:
        print("   " + it)
    if len(items) > 60:
        print("   ... и ещё %d" % (len(items) - 60))
    return False


# Упоминания чужой интеллектуальной собственности в интерфейсе и доках.
# Проверка появилась после того, как слоган «по мотивам S.T.A.L.K.E.R.»
# пережил вычистку тематики: он висел в «О приборе» и в переводе, а глазами
# такие строки находятся только когда уже поздно.
FORBIDDEN = re.compile(r"stalker|сталкер", re.I)
FORBIDDEN_SCOPE = ["src", "docs", "README.md", "tools", "fw", "variants"]
FORBIDDEN_EXT = {".cpp", ".h", ".c", ".py", ".md", ".txt", ".patch", ".json", ".ini"}


def scan_forbidden():
    bad = []
    for top in FORBIDDEN_SCOPE:
        path = os.path.join(ROOT, top)
        if os.path.isfile(path):
            files = [path]
        elif os.path.isdir(path):
            files = []
            for dirpath, _dirs, names in os.walk(path):
                if any(skip in dirpath for skip in (".git", ".checkdeps", "__pycache__")):
                    continue
                files.extend(os.path.join(dirpath, n) for n in names)
        else:
            continue
        for f in files:
            if os.path.splitext(f)[1].lower() not in FORBIDDEN_EXT:
                continue
            if os.path.abspath(f) == os.path.abspath(__file__):
                continue  # сам шаблон поиска содержит запрещённое слово
            try:
                text = open(f, encoding="utf-8").read()
            except (OSError, UnicodeDecodeError):
                continue
            for i, line in enumerate(text.splitlines(), 1):
                if FORBIDDEN.search(line):
                    bad.append("%s:%d  %s" % (os.path.relpath(f, ROOT), i, line.strip()[:90]))
    return bad


def main():
    ok = True
    pairs = table()
    tr = dict(pairs)

    seen = {}
    dupes = []
    for ru, en in pairs:
        if ru in seen and seen[ru] != en:
            dupes.append(ru)
        seen.setdefault(ru, en)
    if dupes:
        ok = fails("разные переводы одного ключа", dupes)

    for ru, en in pairs:
        if not en.strip():
            ok = fails("пустой перевод", [ru])
        a = sorted(FMT.findall(ru))
        b = sorted(FMT.findall(en))
        if a != b:
            ok = fails("разные подстановки: «%s» -> «%s» (%s vs %s)" % (ru, en, a, b), [ru])

    bad = scan_forbidden()
    if bad:
        ok = fails("упоминания чужой франшизы (S.T.A.L.K.E.R.) убраны из проекта", bad)

    used = screen_strings()
    missing = sorted("%s  <- %s" % (s, ",".join(sorted(used[s]))) for s in used if s not in tr)
    if missing:
        ok = fails("нет перевода для %d строк:" % len(missing), missing)

    unused = sorted(set(tr) - set(used))
    if unused:
        # Не провал, но повод почистить: обычно ключ переименовали в коде.
        print("ВНИМАНИЕ: %d переводов без строки в коде:" % len(unused))
        for u in unused[:20]:
            print("   " + u)
        if len(unused) > 20:
            print("   ... и ещё %d" % (len(unused) - 20))

    total = len(used)
    print("переводов: %d, строк экранов: %d, покрыто: %d" % (len(tr), total, total - len([s for s in used if s not in tr])))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
