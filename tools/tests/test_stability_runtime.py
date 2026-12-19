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

    def test_tx_flights(self):
        exercise(r'''
#include "horizon/HzWalletFlight.h"
#include <cassert>
using namespace HzWallet;
int main() {
    Flights f;
    WirePacket p{};
    p.type=Message::Receipt; p.id.bytes[0]=1; p.receiver=22;
    using A=Flights::Action;
    using R=Flights::Admission;
    assert(Flights::finishing(p.type) && !Flights::finishing(Message::Prepare));
    assert(f.admit(p,1,1788000)==R::Accepted);
    assert(f.pending(p) && f.admit(p,2,1788001)==R::Duplicate);
    // Same low byte or peer is not enough to suppress another transaction.
    p.id.bytes[15]=1;
    assert(!f.pending(p));
    p.id.bytes[15]=0;
    uint8_t left=4;
    for (auto t : {1811u,1828u,1836u,1845u,1853u})
        assert(f.due(1,t*1000,true,8000,4,left).action==A::Wait && left==4);
    // Eviction, followed by a failed re-enqueue, costs no air attempts.
    for(int n=0; n<2; ++n) {
        assert(f.due(1,1854000+n,false,8000,4,left).action==A::Normal);
        assert(left==5); --left;
    }
    f.started(1,1862000);
    auto d=f.due(1,1863000,false,8000,4,left);
    assert(d.action==A::Wait && d.delay==7000);
    assert(f.due(1,1870000,false,8000,4,left).action==A::Normal && left==4);
    for(int i=1;i<=4;i++) {
        --left;
        assert(f.due(1,1870000+i*10000,true,8000,4,left).action==A::Wait);
        f.started(1,1870000+i*10000);
        assert(f.due(1,1878000+i*10000,false,8000,4,left).action==A::Normal && left==4-i);
    }
    assert(f.forget(1) && !f.pending(p));
    p.type=Message::Commit;
    assert(f.admit(p,2,0)==R::Accepted);
    p.type=Message::StatusQuery;
    assert(f.pending(p));
    for(int i=0;i<2;i++) assert(f.due(2,1,false,1,4,left).action==A::Normal);
    assert(f.due(2,1,false,1,4,left).action==A::Retire);
    assert(f.forget(2));
    p.type=Message::ProbeWithComment;
    uint32_t t=UINT32_MAX-20000;
    f.open(p.id,p.receiver,t);
    assert(f.admit(p,3,t)==R::Accepted);
    assert(f.expired(3,t+30000));
    assert(f.due(3,t+30000,true,8000,4,left).action==A::Retire);
    f.forget(3);
    f.open(p.id,p.receiver,t);
    assert(f.admit(p,4,t)==R::Accepted);
    f.started(4,t+29000);
    f.started(4,t+31000);
    assert(!f.expired(4,t+58999) && f.expired(4,t+59000));
    f.close(p.id);
    assert(f.expired(4,t+31001) && f.admit(p,5,t+31001)==R::Expired);
    f.forget(4);
    p.type=Message::FinalAck;
    for(uint8_t i=1;i<=16;++i) {
        p.id.bytes[0]=i;
        assert(f.admit(p,i,t)==R::Accepted);
    }
    p.id.bytes[0]=17;
    assert(f.admit(p,17,t)==R::Full);
    assert(f.forget(1) && f.admit(p,17,t)==R::Accepted);
}
''')

    def test_wallet(self):
        exercise((ROOT / "tools/tests/fixtures/wallet/stress.cpp").read_text())


if __name__ == '__main__':
    unittest.main()
