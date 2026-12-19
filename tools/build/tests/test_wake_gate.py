#!/usr/bin/env python3
"""Хост-проверка HorizonWakeGate: пробуждение только одиночным коротким тапом.

Логика гейта решает, попадёт ли касание в LVGL, поэтому её ошибка стоит
дороже любой другой: лишнее пробуждение нажимает невидимую кнопку, а
пропущенное - оставляет командира с погасшим экраном. Компилируем сам
заголовок с -DHORIZON_UI и гоняем сценарии на C++.
"""
import pathlib
import shutil
import subprocess
import sys
import tempfile
import textwrap

ROOT = pathlib.Path(__file__).resolve().parents[3]
GATE = ROOT / "src/horizon/HorizonWakeGate.h"

HARNESS = textwrap.dedent(
    r"""
    #include "horizon/HorizonWakeGate.h"
    #include <cstdio>
    #include <cstring>

    static int failures = 0;
    static void expect(bool cond, const char *what)
    {
        if (!cond) {
            std::printf("FAIL: %s\n", what);
            failures++;
        }
    }

    // Один опрос тача: fingers, координаты, время.
    static bool s(HorizonWakeGate &g, uint32_t t, uint8_t f, int32_t x = 0, int32_t y = 0)
    {
        return g.sample(t, f, x, y);
    }

    int main(void)
    {
        // 1. Одиночный тап 60 мс просыпает ровно один раз, на отпускании.
        {
            HorizonWakeGate g;
            expect(!s(g, 1000, 1), "tap: press не будит");
            expect(!s(g, 1060, 0), "tap: отпускание копит подтверждение");
            expect(s(g, 1110, 0), "tap: через 40+ мс просыпает");
            expect(!s(g, 1160, 0), "tap: второй раз не просыпает");
            g.reset();
            expect(!s(g, 5000, 1), "reset: press");
            expect(!s(g, 5060, 0), "reset: release");
            expect(s(g, 5110, 0), "reset: снова просыпает");
        }
        // 2. Слишком короткий тап (дребезг) не считается.
        {
            HorizonWakeGate g;
            expect(!s(g, 100, 1), "short: press");
            expect(!s(g, 110, 0), "short: release 10 мс");
            expect(!s(g, 400, 0), "short: не просыпает");
        }
        // 3. Долгое касание (ладонь, удержание) не будит.
        {
            HorizonWakeGate g;
            expect(!s(g, 100, 1), "long: press");
            for (uint32_t t = 150; t <= 400; t += 50)
                expect(!s(g, t, 1), "long: держим");
            expect(!s(g, 450, 0), "long: отпустили");
            expect(!s(g, 1500, 0), "long: не просыпает даже после паузы");
        }
        // 4. Два пальца не булят вообще.
        {
            HorizonWakeGate g;
            expect(!s(g, 100, 1), "multi: один палец");
            expect(!s(g, 120, 2), "multi: второй палец");
            expect(!s(g, 160, 0), "multi: отпустили");
            expect(!s(g, 900, 0), "multi: не просыпает");
        }
        // 5. Движение больше 14 px - не тап.
        {
            HorizonWakeGate g;
            expect(!s(g, 100, 1, 100, 100), "move: press");
            expect(!s(g, 130, 1, 130, 100), "move: сдвиг 30 px");
            expect(!s(g, 160, 0, 130, 100), "move: отпустили");
            expect(!s(g, 900, 0), "move: не просыпает");
        }
        // 6. Сдвиг в пределах 14 px - всё ещё тап.
        {
            HorizonWakeGate g;
            expect(!s(g, 100, 1, 100, 100), "small: press");
            expect(!s(g, 120, 1, 110, 108), "small: сдвиг 10/8");
            expect(!s(g, 140, 0, 110, 108), "small: отпустили");
            expect(s(g, 200, 0), "small: просыпает");
        }
        // 7. Второе касание сразу после пробуждения не считается новым тапом.
        {
            HorizonWakeGate g;
            expect(!s(g, 100, 1), "double: первый");
            expect(!s(g, 150, 0), "double: отпустили");
            expect(s(g, 200, 0), "double: просыпает");
            expect(!s(g, 260, 1), "double: палец после пробуждения");
            expect(!s(g, 300, 0), "double: отпустили");
            expect(!s(g, 900, 0), "double: второй раз не просыпает");
        }
        if (failures) {
            std::printf("провалено: %d\n", failures);
            return 1;
        }
        std::printf("ok: HorizonWakeGate\n");
        return 0;
    }
    """
)


def main() -> int:
    compiler = shutil.which("g++")
    if not compiler:
        print("SKIP: g++ не найден")
        return 0
    with tempfile.TemporaryDirectory() as tmp:
        src = pathlib.Path(tmp) / "wake.cpp"
        src.write_text(HARNESS, encoding="utf-8")
        cmd = [
            compiler, "-std=c++17", "-DHORIZON_UI", "-I", str(ROOT / "src"),
            "-I", str(ROOT / "src/horizon"), str(src), "-o", str(pathlib.Path(tmp) / "wake"),
        ]
        build = subprocess.run(cmd, capture_output=True, text=True)
        if build.returncode != 0:
            print("FAIL: сборка теста\n" + build.stderr)
            return 1
        run = subprocess.run([str(pathlib.Path(tmp) / "wake")], capture_output=True, text=True)
        sys.stdout.write(run.stdout)
        if run.returncode != 0:
            sys.stderr.write(run.stderr)
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
