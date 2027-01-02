"""Keep every chat bubble and its small metadata readable in all palettes."""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]


def luminance(color):
    channels = [(color >> shift & 255) / 255 for shift in (16, 8, 0)]
    channels = [v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4 for v in channels]
    return sum(value * weight for value, weight in zip(channels, (0.2126, 0.7152, 0.0722)))


def contrast(a, b):
    low, high = sorted((luminance(a), luminance(b)))
    return (high + 0.05) / (low + 0.05)


class ChatContrast(unittest.TestCase):
    def test_all_palettes(self):
        theme = (ROOT / "src/horizon/HorizonTheme.cpp").read_text(encoding="utf-8")
        blocks = re.findall(r"\{(\.bg = .*?)\},", theme, re.S)
        self.assertEqual(len(blocks), 5)
        for index, block in enumerate(blocks):
            colors = {k: int(v, 16) for k, v in re.findall(r"\.(\w+) = 0x([0-9a-fA-F]+)", block)}
            for foreground, background in (("text", "incoming"), ("text", "outgoing"),
                                           ("dangerText", "danger"), ("text", "panel"),
                                           ("textDim", "panel2"), ("textDim", "panel"),
                                           ("accentText", "accent"), ("text", "tileEnd"),
                                           ("dangerFg", "bg"), ("dangerFg", "panel"),
                                           ("dangerFg", "panel2"), ("dangerFg", "headerBg"),
                                           ("textDim", "headerBg"), ("textDim", "outgoing")):
                with self.subTest(palette=index, foreground=foreground, background=background):
                    self.assertGreaterEqual(contrast(colors[foreground], colors[background]), 4.5)
        chat = (ROOT / "src/horizon/HorizonChatUI.cpp").read_text(encoding="utf-8")
        start = chat.index("void HorizonUI::appendChatBubble(")
        end = chat.index("void HorizonUI::cbMapChatLink(", start)
        bubble = chat[start:end]
        self.assertIn("gmColor(failed ? p.dangerText : p.text)", bubble)
        self.assertIn("lv_color_t mg = fg;", bubble)
        self.assertIn("lv_obj_set_style_text_color(meta, mg", bubble)
        self.assertIn("lv_obj_set_style_text_color(body, fg", bubble)

    def test_tablet_channel_chat_uses_two_pane_navigation(self):
        chat = (ROOT / "src/horizon/HorizonChatUI.cpp").read_text(encoding="utf-8")
        start = chat.index("int16_t HorizonUI::chatPaneX(void) const")
        end = chat.index("void HorizonUI::buildChat(void)", start)
        pane = chat[start:end]
        self.assertIn("return HorizonBoard::ui().twoPane ? HorizonBoard::ui().paneSplit : 0;", pane)
        self.assertIn("if (chatPaneX() > 0)", chat)
        self.assertIn("buildChatNav(top);", chat)
        board = (ROOT / "src/horizon/HorizonBoard.cpp").read_text(encoding="utf-8")
        self.assertIn("m.twoPane = (w > h)", board)
        self.assertIn("m.paneSplit = (int16_t)(w * 30 / 100)", board)

    def test_tactical_settings_wiring_and_memory_budget(self):
        setup = (ROOT / "src/horizon/HorizonSetupUI.cpp").read_text(encoding="utf-8")
        sound = setup.split("void HorizonUI::cbSoundSet(", 1)[1].split("void HorizonUI::cbSoundTest(", 1)[0]
        self.assertNotIn("settingsOpen(SetSel::SOUND)", sound)
        self.assertNotIn("buildSetSound()", sound)
        self.assertIn("lv_obj_add_event_cb(setTheme, cbThemeChanged, LV_EVENT_VALUE_CHANGED", setup)
        display = setup.split("void HorizonUI::buildSetDisplay(",1)[1].split("void HorizonUI::cbBrightness(",1)[0]
        self.assertNotIn('"Применить"', display)
        self.assertIn('cbSetApplyDisplay, LV_EVENT_RELEASED', display)
        apply = setup.split("void HorizonUI::cbSetApplyDisplay(",1)[1].split("// ---------------- настройки: батарея",1)[0]
        self.assertNotIn('showSettings()', apply)
        self.assertNotIn('setBrightness(', apply)
        self.assertNotIn('lv_label_set_text(bl, "< Назад")', setup)
        fw = (ROOT / "fw/horizon_envs.ini").read_text(encoding="utf-8")
        self.assertEqual(fw.count("-D RAM_SIZE=3072"), 1)
        self.assertEqual(fw.count("-D RAM_SIZE=2048"), 1)
        standalone = (ROOT / "platformio.ini").read_text(encoding="utf-8")
        self.assertIn("-D RAM_SIZE=3072", standalone)
        self.assertNotIn("-D RAM_SIZE=6144", standalone)

    def test_vector_buttons_and_terminal_variants(self):
        theme = (ROOT / "src/horizon/HorizonTheme.cpp").read_text()
        header = (ROOT / "src/horizon/HorizonTheme.h").read_text()
        self.assertNotIn("return isMatrix() ?", header)
        self.assertNotIn("isMatrix() ? 0 :", theme)
        setup = (ROOT / "src/horizon/HorizonSetupUI.cpp").read_text()
        self.assertIn("HorizonTheme::icon(edit, HorizonIcon::Edit, 24, p.accentText)", setup)
        self.assertNotIn("lv_label_set_text(el, kGlyphSettings)", setup)
        chat = (ROOT / "src/horizon/HorizonChatUI.cpp").read_text()
        self.assertIn("HorizonTheme::icon(clr, HorizonIcon::Trash, 24, p.dangerFg)", chat)
        ui = (ROOT / "src/horizon/HorizonUI.cpp").read_text()
        confirm = ui.split("void HorizonUI::askConfirm", 1)[1].split("void HorizonUI::cbConfirmOk", 1)[0]
        self.assertIn("HorizonTheme::styleAttentionButton(ok)", confirm)


if __name__ == "__main__":
    unittest.main()
