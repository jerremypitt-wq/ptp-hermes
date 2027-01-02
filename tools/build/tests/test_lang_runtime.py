"""Compile and exercise the real translated LVGL label formatting wrapper."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
LVGL = r'''#pragma once
#include <string>
struct lv_obj_t { std::string text; };
inline void lv_label_set_text(lv_obj_t *label, const char *text) { label->text = text ? text : ""; }
'''
HARNESS = r'''#include "lvgl.h"
#include "horizon/HorizonLang.h"
#include "horizon/HorizonLangWrap.h"
#include <cassert>
#include <string>
// This is intentionally NOT a variadic function. The wrapper must compile
// to machine code here, not try to use va_start() in its caller.
static void render(lv_obj_t *label) {
    lv_label_set_text_fmt(label, "В сети: %u", 42u);
}
int main() {
    lv_obj_t label;
    HorizonLang::set(HorizonLang::Lang::RU);
    render(&label);
    assert(label.text == "В сети: 42");
    lv_label_set_text_fmt(&label, "В сети: %u !", 42u);
    assert(label.text == "В сети: 42 !");
    HorizonLang::set(HorizonLang::Lang::EN);
    render(&label);
    assert(label.text == "Online: 42");
    lv_label_set_text_fmt(&label, "В сети: %u !", 42u);
    assert(label.text == "Online: 42 !");
    assert(std::string(gmTr("Сброс запрошен. Выполнение не подтверждено.")) ==
           "Reset requested. Completion not confirmed.");
    assert(std::string(gmTr("Узлы с экрана удалены. Запрос сброса не подтверждён.")) ==
           "Nodes removed from screen. Reset request not confirmed.");
    assert(std::string(gmTr("Список узлов экрана был заполнен. Некоторые узлы могли не добавиться.")) ==
           "Screen node list was full. Some nodes may not have been added.");
    assert(std::string(gmTr("База радио может забывать узлы независимо от экрана.")) ==
           "The radio can forget nodes independently of this screen.");
    assert(std::string(gmTr("Защита не подтверждена")) == "Privacy not verified");
    assert(std::string(gmTr("Личное сообщение не отправлено")) == "Direct message not sent");
    lv_label_set_text_fmt(&label, "прошивка %s", "2.4.0");
    assert(label.text == "firmware 2.4.0");
    lv_label_set_text_fmt(&label, "Перезапуск: %s (код %d)", gmTr("сторож задачи"), 6);
    assert(label.text == "Restart: task watchdog (code 6)");
    lv_label_set_text_fmt(&label, "%s", "Контакты");
    assert(label.text == "Контакты"); // formatted arguments are not translated a second time
    char toast[220];
    gsnprintf(toast, sizeof(toast), "Точка: %s (нажмите - открыть)", "Контакты");
    assert(std::string(toast).find("Контакты") != std::string::npos);
    (lv_label_set_text)(&label, toast); // готовая пользовательская строка не переводится повторно
    assert(label.text == toast);
    assert(std::string(gmTr("Вкладка карты недоступна")) == "Map tab unavailable");
}
'''


class LanguageRuntime(unittest.TestCase):
    def test_label_formats_compile_and_translate(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ not installed")
        with tempfile.TemporaryDirectory(prefix="gm-lang-") as directory:
            tmp = Path(directory)
            (tmp / "lvgl.h").write_text(LVGL, encoding="utf-8")
            (tmp / "main.cpp").write_text(HARNESS, encoding="utf-8")
            cmd = [cxx, "-std=c++17", "-Wall", "-Wextra", "-I", str(tmp), "-I", str(ROOT / "src"),
                   str(ROOT / "src/horizon/HorizonLang.cpp"), str(tmp / "main.cpp"), "-o", str(tmp / "test")]
            result = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            run = subprocess.run([str(tmp / "test")], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr)


if __name__ == "__main__":
    unittest.main()
