"""Exercise full-cache protection with real HorizonStore and a fake FS.

The adapter is real, NodeStore is a double here; the pinned matrix can reuse
--generate with both real NodeStores. The controller's LogRotate, radio,
encryption, LittleFS and device are not exercised. Set HORIZON_CHAT_SANITIZE=1
to add host ASAN/UBSAN.
"""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
FIXTURES = ROOT / "tools/tests/fixtures/radio_boundary"
PERSISTENCE = FIXTURES / "persistence"
VIEW = (ROOT / "src/horizon/HorizonView.cpp").read_text(encoding="utf-8")


def function(name, source=VIEW):
    start = source.index(name + "(")
    start = source.rfind("\n", 0, start) + 1
    return source[start:source.index("\n}\n", start) + 3]


def harness():
    template = (PERSISTENCE / "history_retention.cpp").read_text(encoding="utf-8")
    marker = "// @ACTUAL_RESTORE_METHODS@"
    if template.count(marker) != 1:
        raise ValueError("history harness must have exactly one insertion point")
    names = ("HorizonView::onRadioNode", "HorizonView::onRadioHeard", "HorizonView::newMessage",
             "HorizonView::onRadioText", "HorizonView::restoreMessage", "HorizonView::notifyMessagesRestored")
    return template.replace(marker, "\n".join(function(name) for name in names))


class ChatRetentionRuntime(unittest.TestCase):
    def test_actual_history_and_full_cache_across_profiles(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ unavailable")
        with tempfile.TemporaryDirectory(prefix="gm-chat-retention-") as directory:
            tmp = Path(directory)
            source = tmp / "history.cpp"
            source.write_text(harness(), encoding="utf-8")
            for panel in ("35", "50", "70"):
                for firmware in (False, True):
                    with self.subTest(panel=panel, firmware=firmware):
                        binary = tmp / f"history-{panel}-{int(firmware)}"
                        flags = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror"]
                        if os.environ.get("HORIZON_CHAT_SANITIZE") == "1":
                            flags += ["-O1", "-g", "-fno-pie", "-no-pie", "-fno-omit-frame-pointer",
                                      "-fsanitize=address,undefined"]
                        cmd = ([cxx] + flags + ["-DARCH_PORTDUINO", "-DARDUINO_ARCH_ESP32", f"-DHORIZON_PANEL_{panel}",
                               "-DHORIZON_PACKET_LINK" if firmware else "-DARCH_ESP32",
                               "-I", str(PERSISTENCE), "-I", str(FIXTURES), "-I", str(ROOT / "src"),
                               str(ROOT / "src/horizon/HorizonMeshtasticRadio.cpp"),
                               str(ROOT / "src/horizon/HorizonMeshtasticRx.cpp"),
                               str(ROOT / "src/horizon/HorizonStore.cpp"), str(ROOT / "src/horizon/HorizonStrings.cpp"),
                               str(source), "-o", str(binary)])
                        built = subprocess.run(cmd, capture_output=True, text=True)
                        self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
                        env = os.environ.copy()
                        if os.environ.get("HORIZON_CHAT_SANITIZE") == "1":
                            env["ASAN_OPTIONS"] = "detect_leaks=1:halt_on_error=1"
                            env["UBSAN_OPTIONS"] = "halt_on_error=1"
                        run = subprocess.run([str(binary)], capture_output=True, text=True, env=env)
                        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_warning_and_detector_throttle_with_ui_doubles(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ unavailable")
        ui = (ROOT / "src/horizon/HorizonUI.cpp").read_text(encoding="utf-8")
        tools = (ROOT / "src/horizon/HorizonToolsUI.cpp").read_text(encoding="utf-8")
        template = (FIXTURES / "capacity_ui_harness.cpp").read_text(encoding="utf-8")
        marker = "// @ACTUAL_UI_METHODS@"
        self.assertEqual(template.count(marker), 1)
        # Execute the real early-exit guard as well; the remaining LVGL
        # rendering is a double and cannot establish actual visibility.
        guard = function("HorizonUI::refreshDetector", tools).split("    const HorizonPalette", 1)[0]
        guard += "    ++refreshCount; detectorWarning = view->nodeAdmissionBlocked();\n}\n"
        actual = "\n".join((function("HorizonUI::addNodeStorageNotices", ui),
                            function("HorizonUI::maybeShowNodeCapacityNotice", ui),
                            function("HorizonUI::maybeShowRadioSaveNotice", ui),
                            function("HorizonUI::maybeShowHistorySaveNotice", ui),
                            function("HorizonUI::maybeShowConfigSaveNotice", ui),
                            function("HorizonUI::maybeShowDmCacheNotice", ui),
                            function("HorizonUI::refreshTools", tools), guard))
        with tempfile.TemporaryDirectory(prefix="gm-capacity-ui-") as directory:
            source = Path(directory) / "ui.cpp"
            binary = Path(directory) / "ui"
            source.write_text(template.replace(marker, actual), encoding="utf-8")
            flags = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror"]
            if os.environ.get("HORIZON_CHAT_SANITIZE") == "1":
                flags += ["-O1", "-g", "-fno-pie", "-no-pie", "-fno-omit-frame-pointer",
                          "-fsanitize=address,undefined"]
            built = subprocess.run([cxx, *flags, str(source), "-o", str(binary)], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_warning_is_wired_to_status_and_lists(self):
        view = (ROOT / "src/horizon/HorizonView.cpp").read_text(encoding="utf-8")
        ui = (ROOT / "src/horizon/HorizonUI.cpp").read_text(encoding="utf-8")
        header = (ROOT / "src/horizon/HorizonView.h").read_text(encoding="utf-8")
        contacts = (ROOT / "src/horizon/HorizonChatUI.cpp").read_text(encoding="utf-8")
        tools = (ROOT / "src/horizon/HorizonToolsUI.cpp").read_text(encoding="utf-8")
        setup = (ROOT / "src/horizon/HorizonSetupUI.cpp").read_text(encoding="utf-8")
        self.assertIn("result == HzNodeWriteResult::Full && !nodeAdmissionBlocked_", view)
        self.assertIn("bool nodeAdmissionBlocked(void) const", header)
        self.assertIn("bool radioAdmissionBlocked(void) const", header)
        self.assertIn("view->nodeAdmissionBlocked() || view->radioAdmissionBlocked()", ui)
        self.assertIn("nodeIncomplete ? \"В сети: %u !\"", ui)
        self.assertIn("current == Screen::LOCK || horizonPanelAsleep()", ui)
        self.assertIn("current != Screen::TOOL_DETECTOR && view->takeNodesDirty()", ui)
        self.assertIn("maybeShowNodeCapacityNotice();", ui)
        self.assertIn("maybeShowRadioSaveNotice();", ui)
        self.assertLess(ui.index("    maybeShowRadioSaveNotice();"), ui.index("    maybeShowNodeCapacityNotice();"))
        self.assertIn('setStatusText(stLink, "%s", "FS!")', ui)
        self.assertIn('if (view->radioSaveFailed())', function("HorizonUI::buildSetAbout", setup))
        self.assertIn("addNodeStorageNotices(contactsList)", contacts)
        detector = function("HorizonUI::refreshDetector", tools)
        self.assertIn("addNodeStorageNotices(detList)", detector)
        self.assertIn("view->pokeNodesDirty();", detector.split("const HorizonPalette", 1)[0])
        # Text/format translations and the warning on deliberate NodeDB reset.
        table = (ROOT / "src/horizon/HorizonLang.cpp").read_text(encoding="utf-8")
        self.assertIn('"Список узлов экрана был заполнен. Некоторые узлы могли не добавиться."', table)
        self.assertIn('"Радио не добавило узел: база полна или мало памяти."', table)
        self.assertIn('"База радио может забывать узлы независимо от экрана."', table)
        self.assertIn('"Ошибка базы или записи радио. Данные могут не сохраняться."', table)
        notices = function("HorizonUI::addNodeStorageNotices", ui)
        self.assertIn('if (view->nodeAdmissionBlocked())', notices)
        self.assertNotIn("radioHint", notices)
        self.assertIn('"В сети: %u !", "Online: %u !"', table)
        self.assertIn("сведения о ключах могут пропасть", table)
        # Извлекаем ветку после предупреждающего текста: её тост не должен
        # затирать отказ или отсутствие связи, показанные видом.
        warning = setup.index("Забыть все узлы сети, включая собеседников?")
        reset = setup[warning:setup.index('} else if (id == 2) {', warning)]
        self.assertIn("self->view->resetNodeDb()", reset)
        self.assertNotIn("self->toast(", reset)


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--generate":
        Path(sys.argv[2]).write_text(harness(), encoding="utf-8")
    else:
        unittest.main()
