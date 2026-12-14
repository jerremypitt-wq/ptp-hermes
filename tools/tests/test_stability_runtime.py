"""Host stress checks for 10-53..55 and 12-01, no radio hardware."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'fw'))
import overlay


def exercise(source):
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "stress.cpp"
        path.write_text(source)
        flags = ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-O1', '-I', str(ROOT/'src')]
        if os.environ.get('HORIZON_CHAT_SANITIZE') == '1':
            flags += ['-fsanitize=address,undefined', '-fno-pie', '-no-pie']
        subprocess.run(['g++', *flags, str(path), '-o', str(path.with_suffix(''))], check=True)
        subprocess.run([str(path.with_suffix(''))], check=True)


class Stability(unittest.TestCase):
    def test_mesh_wallet_observation(self):
        before, after = [item[1].decode() for item in overlay.MESH_OWNER_PATCHES[-2:]]
        exercise(r"""
#include "horizon/HzWalletWire.h"
#include <cassert>
#include <cstdio>
#include <string>
constexpr int RX_SRC_USER=1, meshtastic_MeshPacket_decoded_tag=2, meshtastic_PortNum_PRIVATE_APP=256;
struct Packet {
    uint32_t id=42, to=22;
    bool pki_encrypted=true;
    int which_payload_variant=2;
    struct {
        unsigned portnum=256;
        struct { uint8_t bytes[128]{}; size_t size=0; } payload;
    } decoded;
};
std::string logText;
#define LOG_DEBUG(...) do {char msg[160]; snprintf(msg,sizeof(msg),__VA_ARGS__);logText+=msg;}while(0)
void observe(Packet *p, int src) {
""" + before + r"""
    p=nullptr; // Router owns the message now
    int res=32;
    struct {int free=0,maxlen=16;} qs;
""" + after + r"""
}
int main() {
    Packet packet;
    HzWallet::WirePacket frame{};
    frame.type=HzWallet::Message::Probe;
    frame.sender=11;frame.receiver=22;frame.id.bytes[0]=77;
    auto &data=packet.decoded.payload;
    assert(HzWallet::encodeWire(frame,data.bytes,sizeof(data.bytes),data.size));
    observe(&packet,1);
    assert(logText.find("HZTX packet=0000002a tag=")==0);
    assert(logText.find("type=8HZQ packet=0000002a result=32 free=0 max=16")!=std::string::npos);
    logText.clear();
    observe(&packet,0);
    packet.pki_encrypted=false;observe(&packet,1);
    packet.pki_encrypted=true;packet.to=21;observe(&packet,1);
    packet.to=22;data.bytes[2]^=1;observe(&packet,1);
    assert(logText.empty());
}
""")

    def test_driver_branches(self):
        # Compile the actual managed insertion sites. Fake the peripheral only.
        driver = [p[1].decode() for p in overlay.TX_DRIVER_PATCHES]
        clean = overlay.LOG_DRIVER_PATCHES[1][1].decode()
        exercise(r'''
#include <cassert>
#include <cctype>
#include <cstring>
struct Driver;
struct Packet {};
struct RadioTxHooks { static void packetReleased(Driver*, Packet*); };
struct Driver {
    Packet packet;
    Packet *sendingPacket = nullptr;
    int txDrop=0, hooks=0, releases=0, timers=0, irqValue=0;
    struct Pool {
        Driver *owner;
        void release(Packet *p) {assert(!owner->sendingPacket && p == &owner->packet); ++owner->releases;}
    } packetPool{this};
    bool startSend(Packet *p) {
        sendingPacket=p;
''' + driver[1] + r'''
        return false;
    }
    void setTransmitDelay() {++timers;}
    void dispatch() {
        auto txp=&packet;
''' + driver[0] + r'''
    }
    int checkIrq(int) { return irqValue; }
    bool done() {
        auto iface=this;
        constexpr int RADIOLIB_IRQ_TX_DONE=0;
''' + driver[2] + r'''
            return true;
        }
        return false;
    }
};
void RadioTxHooks::packetReleased(Driver *d, Packet *p) {
    assert(!d->sendingPacket && p == &d->packet); ++d->hooks;
}
void sanitize(char *printBuf, size_t len) {
''' + clean + r'''
            printBuf[f]='#';
    }
}
int main() {
    Driver d;
    for(int i=1;i<=10000;++i) {
        d.dispatch();
        assert(!d.sendingPacket && d.txDrop==i && d.hooks==i && d.releases==i && d.timers==i);
    }
    for (int i=-128;i<=1;i++) {d.irqValue=i;assert(d.done()==(i==1));}
    char line[]="Проверка Ёё\n\x1b\x80\xd0";
    sanitize(line, sizeof(line)-1);
    assert(!strcmp(line,"Проверка Ёё\n###"));
    char truncated[]="Я"; sanitize(truncated,1); assert(truncated[0]=='#');
}
''')

    def test_missing_wallet_key(self):
        view = (ROOT / 'src/horizon/HorizonView.cpp').read_text(encoding="utf-8")
        header = (ROOT / 'src/horizon/HorizonView.h').read_text(encoding="utf-8")
        request = header[header.index('struct WalletRequest {'):header.index('} walletRequest;')+len('} walletRequest;')]
        start = view.rindex('namespace {', 0, view.index('constexpr uint32_t kWalletProbeTimeoutMs'))
        tick = view.index('void HorizonView::walletRecoverTick(')
        callbacks = (view[start:view.index('const char *HorizonView::walletCallsign(')] +
                     view[tick:view.index('\n}\n', tick)+3])
        fixture = (ROOT / 'tools/tests/fixtures/wallet/key_exchange.cpp').read_text(encoding="utf-8")
        exercise(fixture.replace('// @REQUEST@', request).replace('// @CALLBACKS@', callbacks))

    def test_wallet(self):
        exercise((ROOT / "tools/tests/fixtures/wallet/stress.cpp").read_text())


if __name__ == '__main__':
    unittest.main()
