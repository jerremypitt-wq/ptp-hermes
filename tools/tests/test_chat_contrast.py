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
        theme = (ROOT / "src/germes/GermesTheme.cpp").read_text(encoding="utf-8")
        blocks = re.findall(r"\{\.bg = (.*?)\},", theme, re.S)
        self.assertEqual(len(blocks), 6)
        for index, block in enumerate(blocks):
            colors = {k: int(v, 16) for k, v in re.findall(r"\.(\w+) = 0x([0-9a-fA-F]+)", block)}
            for foreground, background in (("text", "incoming"), ("text", "outgoing"),
                                           ("dangerText", "danger")):
                with self.subTest(palette=index, foreground=foreground, background=background):
                    self.assertGreaterEqual(contrast(colors[foreground], colors[background]), 4.5)
        chat = (ROOT / "src/germes/GermesChatUI.cpp").read_text(encoding="utf-8")
        start = chat.index("void GermesUI::appendChatBubble(")
        end = chat.index("void GermesUI::cbMapChatLink(", start)
        bubble = chat[start:end]
        self.assertIn("gmColor(failed ? p.dangerText : p.text)", bubble)
        self.assertIn("lv_color_t mg = fg;", bubble)
        self.assertIn("lv_obj_set_style_text_color(meta, mg", bubble)
        self.assertIn("lv_obj_set_style_text_color(body, fg", bubble)


if __name__ == "__main__":
    unittest.main()
