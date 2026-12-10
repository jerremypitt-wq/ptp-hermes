"""Extract actual methods; no copied/reimplemented settings lifecycle."""
from pathlib import Path
import re
import sys
ROOT=Path(__file__).resolve().parents[2]
s=(ROOT/'src/horizon/HorizonSetupUI.cpp').read_text()
h=(ROOT/'src/horizon/HorizonUI.h').read_text()
def method(name, s=s):
    start=s.index('HorizonUI::'+name+'(')
    start=s.rfind('\n',0,start)+1
    return s[start:s.index('\n}\n',start)+3]
start=s.index('namespace {\nstruct SetItem')
items=s[start:s.index('} // namespace',start)+len('} // namespace')]
enums='\n'.join(re.search(r'enum class '+name+r' : uint8_t \{.*?\n    \};',h,re.S).group() for name in ('Screen','SetSel'))
fields='walletBody setNav setPane setContent setBackRow setApplyBtn kbd kbdMatrix kbdTarget setBrightness setBrightnessVal setTimeout setOrientation setTheme setDetailCh setDetailName setDetailKey setRegion setPreset setHops setRole setTx setVbatScale setVbatInfo timeHVal timeMVal timeDVal timeMoVal timeYVal timeCur pinOld pinNew1 pinNew2 lockTimeoutControls'
source=(ROOT/'tools/tests/fixtures/ui_layout/settings.cpp').read_text()
source=source.replace('// @ENUMS@',enums).replace('// @FIELDS@','\n'.join('lv_obj_t *'+f+'=nullptr;' for f in fields.split()))
source=source.replace('// @METRICS@',re.search(r'struct Metrics \{.*?\n\};', (ROOT/'src/horizon/HorizonBoard.h').read_text(),re.S).group())
board = (ROOT / 'src/horizon/HorizonBoard.cpp').read_text()
metrics_fn = 'Metrics metricsFor(' + board.split('Metrics metricsFor(', 1)[1].split('\nMetrics cached', 1)[0]
source = source.replace('// @METRICS_FN@', metrics_fn)
helpers=s[s.index('static uint8_t displayThemeCount()'):s.index('void HorizonUI::buildSettings')].split('static const char *displayThemeName', 1)[0]
source=source.replace('// @METHODS@',items+'\n'+helpers+'\n'+'\n'.join(method(n) for n in ('cbSetNav','showMaster','setNavBuild','setNavSelect','setBody','addSetBackRow','settingsOpen','cbThemeChanged','cbSoundSet','cbSoundToggle','screenFor','cbLockToggle','cbLockTimeout')))
source += '\n'.join(method(n,(ROOT/'src/horizon/HorizonToolsUI.cpp').read_text()) for n in ('beginToolScreen','ensureToolNav'))
source += '\n'.join(method(n,(ROOT/'src/horizon/HorizonUI.cpp').read_text()) for n in ('kbdShow','kbdHide','addStatusBar'))
source += method('chatPaneX',(ROOT/'src/horizon/HorizonChatUI.cpp').read_text())
Path(sys.argv[1]).write_text(source)
