"""Generate a host fixture with the real contacts layout, theme and refresh callback."""
from pathlib import Path
import sys

root = Path(__file__).resolve().parents[2]
board = (root / "src/horizon/HorizonBoard.cpp").read_text(encoding="utf-8")
chat = (root / "src/horizon/HorizonChatUI.cpp").read_text(encoding="utf-8")
fixture = (root / "tools/tests/fixtures/ui_layout/contacts.cpp").read_text(encoding="utf-8")
metrics = board[board.index("namespace {\n\nMetrics metricsFor"):board.index("const Metrics &ui(void)")]
ui = (root / "src/horizon/HorizonUI.h").read_text(encoding="utf-8")
rows = ui[ui.index("    struct ContactRow {"):ui.index("    void refreshContactTimes(")]
layout = chat[chat.index("void HorizonUI::buildContacts(void)"):chat.index("void HorizonUI::cbFilter(")]
maps = (root / "src/horizon/HorizonMapUI.cpp").read_text(encoding="utf-8")
filters = maps[maps.index("static void styleMapFilter("):maps.index("void HorizonUI::mapToggleFilter(")]
filters += maps[maps.index("void HorizonUI::mapBuildFilterPanel("):maps.index("void HorizonUI::cbMapFilter(")]
layout += "\n" + filters
Path(sys.argv[1]).write_text(fixture.replace("// @METRICS@", metrics).replace("// @ROWS@", rows).replace("// @CONTACTS@", layout), encoding="utf-8")
