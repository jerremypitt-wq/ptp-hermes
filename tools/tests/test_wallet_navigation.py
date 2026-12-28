"""Run the unmodified UI handlers with a host dropdown and two changing peer lists."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2] / 'src/horizon'


def handler(unit, name):
    text = (ROOT / (unit + '.cpp')).read_text(encoding='utf-8')
    pos = text.index('void HorizonUI::' + name + '(')
    return text[pos:text.index('\n}', pos) + 2]


class WalletNavigation(unittest.TestCase):
    def test_handlers(self):
        src = r"""
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
bool sleeping=false;
bool horizonPanelAsleep(){return sleeping;}
struct HorizonConfig {
    bool walletEnabled=true, writable=true;
    bool save(){return writable;}
    static HorizonConfig& instance(){static HorizonConfig c; return c;}
};
struct Dropdown { bool open=false; unsigned index=0; std::string choices; };
bool lv_dropdown_is_open(Dropdown *d){return d->open;}
void lv_dropdown_close(Dropdown *d){d->open=false;}
auto lv_dropdown_get_selected(Dropdown *d){return d->index;}
auto lv_dropdown_get_options(Dropdown *d){return d->choices.c_str();}
void lv_dropdown_set_selected(Dropdown *d, unsigned i){d->index=i;}
void lv_dropdown_set_options(Dropdown *d,const char *s){d->choices=s; d->index=0;}
const char* gmTr(const char *s){return s;}
struct View {
    int queries=0, scans=0, traces=0, enumerations=0;
    std::vector<uint32_t> peers;
    std::vector<uint32_t> walletRecipientNodes(){++enumerations;return peers;}
    const char* walletCallsign(uint32_t id){return id==43 ? "Beta" : "Alpha";}
    void announceWalletPresence(bool discover){assert(discover); ++queries;}
    void stopScan(){++scans;}
    void stopTrace(){++traces;}
};
enum class Screen {LOCK,BOOT,PROFILE_RESTART,WALLET_SEND,MENU,TOOL_SCAN,TOOL_ROUTE};
struct HorizonUI {
    Screen current=Screen::WALLET_SEND;
    View *view=nullptr;
    Dropdown *walletRecipient=nullptr;
    uint32_t walletMissingPeer=0,walletContact=0,walletSearchAt=0,walletListMs=0;
    uint8_t walletSearchTries=0;
    bool walletWasAsleep=false;
    std::vector<uint32_t> walletPeers;
    bool modal=false, displayDirty=false, toolPane=false, mapPickMode=false;
    bool dossierReturnToSettings=false, channelsDirty=false;
    int prompts=0, errors=0;
    void toast(const char*){++errors;}
    void showMenu(){current=Screen::MENU;}
    void confirmChannelRestart(bool home){assert(home);++prompts;}
    void returnHome();
    void updateWalletRecipients();
    void pollWalletDiscovery(uint32_t now);
};
"""
        src += handler('HorizonSetupUI', 'updateWalletRecipients')
        src += handler('HorizonUI', 'pollWalletDiscovery')
        src += handler('HorizonUI', 'returnHome')
        src += r"""
int main() {
    HorizonUI ui;
    Dropdown d;
    View v;
    ui.view=&v; ui.walletRecipient=&d;
    {
        HorizonUI form; Dropdown menu; View radio;
        form.view=&radio; form.walletRecipient=&menu;
        radio.peers={42,43}; form.updateWalletRecipients();
        menu.index=2;
        radio.peers={42};
        form.pollWalletDiscovery(1100);
        // Losing the selected peer is a reason for bounded discovery even
        // if another wallet remains. Never select a replacement on our own.
        assert(menu.index==0 && radio.queries==1);
        for(unsigned t=2;t<=120;++t)form.pollWalletDiscovery(1000*t);
        assert(radio.queries==3 && !menu.index);
        radio.peers={43,42};form.pollWalletDiscovery(121000);
        assert(!menu.index && !form.walletMissingPeer && radio.queries==3);
        menu.index=1;radio.peers={42};form.pollWalletDiscovery(122000);
        menu.index=1;form.pollWalletDiscovery(123000);
        assert(!form.walletMissingPeer && form.walletPeers[menu.index-1]==42);
    }
    ui.walletContact=43; v.peers={42,43,44};
    ui.updateWalletRecipients();
    assert(ui.walletPeers==std::vector<uint32_t>{43} && d.index==1);
    assert(d.choices.find("Beta")!=std::string::npos && d.choices.find("Alpha")==std::string::npos);
    d.open=true; sleeping=true; ui.pollWalletDiscovery(3);
    assert(!v.queries && ui.walletWasAsleep);
    v.peers={42,44}; sleeping=false;
    uint32_t wake=UINT32_MAX-1000;
    ui.pollWalletDiscovery(wake);
    assert(!d.open && ui.walletPeers.empty() && d.index==0 && v.queries==1);
    ui.pollWalletDiscovery(wake+29999); assert(v.queries==1);
    ui.pollWalletDiscovery(wake+30000); assert(v.queries==2);
    ui.pollWalletDiscovery(wake+60000);
    ui.pollWalletDiscovery(wake+120000); assert(v.queries==3);
    v.peers={44,43}; ui.pollWalletDiscovery(wake+121000);
    assert(d.index==1 && ui.walletPeers[0]==43);
    ui.walletContact=0;
    ui.updateWalletRecipients(); assert(d.index==2);
    v.peers={44}; ui.updateWalletRecipients(); assert(!d.index && ui.walletMissingPeer==43);
    d.index=1; ui.updateWalletRecipients(); assert(!ui.walletMissingPeer);
    sleeping=true; ui.pollWalletDiscovery(200000);
    sleeping=false; ui.current=Screen::LOCK; ui.pollWalletDiscovery(201000);
    ui.returnHome(); assert(ui.current==Screen::LOCK && v.queries==3);
    ui.current=Screen::MENU; ui.pollWalletDiscovery(201100); ui.pollWalletDiscovery(201200);
    assert(v.queries==3); // waking to the menu must not query the entire mesh
    ui.current=Screen::WALLET_SEND;
    sleeping=true; ui.pollWalletDiscovery(202000); sleeping=false; ui.pollWalletDiscovery(202500);
    assert(v.queries==3 && !ui.walletPeers.empty());
    const int before=v.enumerations;
    for(unsigned t=200;t<=60000;t+=200)ui.pollWalletDiscovery(202500+t);
    assert(v.enumerations-before==60 && v.queries==3);
    HorizonConfig::instance().walletEnabled=false;
    sleeping=true; ui.pollWalletDiscovery(203000); sleeping=false; ui.pollWalletDiscovery(204000);
    assert(v.queries==3);
    ui.current=Screen::TOOL_ROUTE; ui.modal=true;
    ui.returnHome(); assert(!v.traces && ui.current==Screen::TOOL_ROUTE);
    ui.modal=false; ui.displayDirty=true; HorizonConfig::instance().writable=false;
    ui.returnHome(); assert(ui.errors==1 && ui.displayDirty && !v.traces);
    HorizonConfig::instance().writable=true; ui.mapPickMode=ui.dossierReturnToSettings=true;
    ui.returnHome(); assert(!ui.displayDirty && !ui.mapPickMode && !ui.dossierReturnToSettings);
    assert(ui.current==Screen::MENU && v.traces==1);
    ui.current=Screen::TOOL_SCAN; ui.channelsDirty=true; ui.returnHome();
    assert(v.scans==1 && !ui.channelsDirty && ui.prompts==1);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'nav'
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-x', 'c++',
                            '-', '-o', str(exe)], input=src, text=True, check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
