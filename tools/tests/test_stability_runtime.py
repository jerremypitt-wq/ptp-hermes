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
    def test_control_broadcasts_before_reliable_copy(self):
        # Compile the actual hook in handleToRadio(), including release on suppression.
        snippet = next(new.decode() for _,new,_ in overlay.MESH_OWNER_PATCHES
                        if b'HzServiceTx::' in new and b'sendToMesh(a,' in new)
        exercise(r"""
#include <cassert>
#include <cstring>
#include "horizon/HzContactDiscovery.h"
#include "horizon/HzWalletPresence.h"
#include "horizon/HzWalletFlight.h"
constexpr int RX_SRC_USER=1, meshtastic_MeshPacket_decoded_tag=2, meshtastic_PortNum_PRIVATE_APP=256,
              meshtastic_PortNum_TEXT_MESSAGE_APP=1;
#include "horizon/HzServiceTx.h"
namespace Time { uint32_t now=UINT32_MAX-9000; uint32_t getMillis() { return now; } }
struct Packet {
    uint32_t id=1, from=0, to=UINT32_MAX;
    unsigned channel=1, hop_limit=7;
    bool pki_encrypted=false, want_ack=true;
    int which_payload_variant=2;
    struct {
        unsigned portnum=256;
        bool want_response=false;
        struct { uint8_t bytes[233]{}; size_t size=0; } payload;
    } decoded;
};
unsigned sent=0, copies=0, released=0;
uint32_t queued=0, waiting=0;
struct Router {
    Router* getRadioIface() { return this; }
    bool findInTxQueue(uint32_t from, uint32_t id) { assert(from==77); return queued==id || waiting==id; }
} stack, *router=&stack;
struct NodeDB {uint32_t getNodeNum(){ return 77; }} nodes,*nodeDB=&nodes;
struct Pool { void release(Packet*) {++released;} } packetPool;
#define LOG_DEBUG(...) ((void)0)
void sendToMesh(Packet *a, int) { ++sent; copies+=a->want_ack; queued=a->id; }
void submit(Packet *a) {
""" + snippet + r"""
}
int main() {
    Packet p;
    auto &body=p.decoded.payload;
    uint8_t presence[HzWallet::kPresenceWireSize];
    HzWallet::encodePresence(presence,123,false);
    memcpy(body.bytes,presence,sizeof presence); body.size=sizeof presence;
    submit(&p); assert(sent==1 && copies==0);
    p.id++; p.want_ack=true; submit(&p); assert(sent==1 && released==1);
    // Previous packet evicted or already aired. Same data must be allowed again.
    queued=0; p.id++; p.want_ack=true; submit(&p); assert(sent==2 && !copies);
    p.channel++; p.id++; p.want_ack=true; submit(&p); assert(sent==3);
    p.hop_limit--; p.id++; p.want_ack=true; submit(&p); assert(sent==4);
    body.bytes[5]=1; p.id++; p.want_ack=true; submit(&p); assert(sent==5 && !copies);
    body.bytes[5]=2; p.id++; p.want_ack=true; submit(&p); assert(copies==1);
    uint8_t contact[HzContactDiscovery::capacity];
    for (bool ask : {true,false}) {
        body.size=HzContactDiscovery::encode(contact,ask,"rank.1","group.a","А");
        memcpy(body.bytes,contact,body.size); p.id++; p.want_ack=true; submit(&p);
        assert(!p.want_ack);
        body.bytes[4]++; p.id++; p.want_ack=true; submit(&p); assert(p.want_ack);
    }
    p.decoded.portnum=1;
    auto text=[&](const char* msg) { body.size=strlen(msg); memcpy(body.bytes,msg,body.size);
        p.id++; p.want_ack=true; submit(&p); };
    text("GM:DOSSIER2:r.1:g.1:0:Alice"); assert(!p.want_ack);
    text("GM:DOSSIER2:r.1:g.1:0:Bob"); assert(!p.want_ack);
    for(auto msg : {"GM:DOSSIER2:bad","GM:POI:1","hello"}) { text(msg); assert(p.want_ack); }
    p.to=22; text("GM:DOSSIER2:r.1:g.1:0:Alice"); assert(p.want_ack);
    p=Packet{}; p.id=100; p.hop_limit=1;
    uint8_t query[HzWallet::kKeyQuerySize];
    auto ask=[&](uint32_t peer) {
        HzWallet::encodeKeyQuery(query,peer); memcpy(body.bytes,query,sizeof query);
        body.size=sizeof query; p.id++; p.want_ack=true; submit(&p);
    };
    ask(0);assert(p.want_ack);ask(UINT32_MAX);assert(p.want_ack);
    p.to=12; ask(12); assert(p.want_ack); p.to=UINT32_MAX;
    p.pki_encrypted=true; ask(12); assert(p.want_ack); p.pki_encrypted=false;
    p.decoded.want_response=true; ask(12); assert(p.want_ack); p.decoded.want_response=false;
    p.which_payload_variant=3; ask(12); assert(p.want_ack); p.which_payload_variant=2;
    p.from=31; ask(12); assert(p.want_ack); p.from=0;
    HzWallet::TxId tx{};tx.bytes[0]=1;
    HzWallet::flights().open(tx,12,Time::now);
    ask(12); assert(!p.want_ack);
    uint32_t first=queued; waiting=first;
    Time::now+=15000; ask(12); assert(queued==first);
    ask(13); assert(!p.want_ack && queued!=first);
    assert(!HzServiceTx::queue().takeExpired(&p,queued,Time::now));
    Packet other; assert(!HzServiceTx::queue().takeExpired(&other,first,Time::now));
    Time::now+=15000;
    assert(HzServiceTx::queue().takeExpired(&p,first,Time::now));
    assert(!HzServiceTx::queue().takeExpired(&p,0x1234,Time::now));
    waiting=0; HzWallet::flights().close(tx);
    tx.bytes[0]=2;HzWallet::flights().open(tx,12,Time::now);
    ask(12);assert(!p.want_ack && queued!=first);
    HzWallet::flights().close(tx);
    assert(HzServiceTx::queue().takeExpired(&p,queued,Time::now));
    // A completed key request cannot poison a future ID on this channel.
    assert(!HzServiceTx::queue().takeExpired(&p,queued,Time::now));
}
""")

    def test_mesh_wallet_observation(self):
        before, after = [item[1].decode() for item in overlay.MESH_OWNER_PATCHES[len(overlay.PREVIOUS_MESH_TRACE_PATCHES)+1:len(overlay.PREVIOUS_MESH_WALLET_PATCHES)]]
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
        receive = view.index('bool HorizonView::onRadioPrivatePayload(')
        tick = view.index('void HorizonView::walletRecoverTick(')
        callbacks = (view[start:view.index('const char *HorizonView::walletCallsign(')] +
                     view[receive:view.index('\n}\n', tick)+3])
        fixture = (ROOT / 'tools/tests/fixtures/wallet/key_exchange.cpp').read_text(encoding="utf-8")
        exercise(fixture.replace('// @REQUEST@', request).replace('// @CALLBACKS@', callbacks))

    def test_diagnostic_snapshot_and_uart_overflow(self):
        source = (ROOT / 'src/horizon/HorizonUsbService.cpp').read_text(encoding='utf-8')
        mirror = source[source.index('class UartLogMirror'):source.index('\n#endif', source.index('void sendNextLogLine()'))]
        snapshot = source[source.index('uint32_t diagnosticRun()'):source.index('\n#endif\n\nvoid handleCommand')]
        exercise(r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#define HORIZON_PANEL_50
#include "horizon/HorizonBatteryStats.h"
#include "horizon/HorizonActivity.h"
struct HorizonFuel {
 static HorizonFuel instance(){return {};}
 unsigned readErrors() const {return 3;}
};
using portMUX_TYPE=int;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)(p))
#define portEXIT_CRITICAL(p) ((void)(p))
struct Print {virtual size_t write(uint8_t)=0;virtual size_t write(const uint8_t*,size_t)=0;};
struct {
 unsigned calls=0; std::string sent;
 void write(const uint8_t *data,size_t n) {
    assert(n && n<=32); ++calls;
    sent.append(reinterpret_cast<const char *>(data),n);
 }
} Serial;
struct {
 std::string sent;
 int availableForWrite() const {return 128;}
 size_t write(const uint8_t *data, size_t count) {
     sent.append(reinterpret_cast<const char *>(data), count);
     return count;
 }
} serviceUsb;
struct {
 struct Timer {unsigned seconds(unsigned t) const {assert(t==2345);return 1800;} bool saveFailed=false, persistenceBlocked=false;} battery;
 const auto &deviceRuntime() const {return battery;}
 unsigned diagnosticScreen() const {return 10;}
 unsigned diagnosticMaxGap() const {return 501;}
 bool radioConnected() const {return true;}
 auto getUI() const {return this;}
} view, *serviceView=&view;
struct {unsigned getFreeHeap(){return 80;} unsigned getMinFreeHeap(){return 70;} unsigned getFreePsram(){return 99;}} ESP;
struct HorizonConfig {static HorizonConfig instance(){return {};} bool loadFailed(){return true;}};
struct {uint8_t app_elf_sha256[32]={0xab};} image;
auto esp_app_get_description(){return &image;}
unsigned esp_random(){return 0xabcd;}
int esp_reset_reason(){return 1;}
unsigned millis(){return 2345;}
const char *serviceVersion="2.11.13", *servicePanel="50";
std::string out;
void writeLine(const char *s){out+=s;}
''' + mirror + snapshot + r'''
int main(){
 for(int i=0;i<17;++i){uartLog.write('a');uartLog.write('\n');}
 for(unsigned i=0;i<300;++i)uartLog.write('b');
 uartLog.write('\n');
 diagnosticSnapshot();
 assert(out.find("HZSC/1 DIAG run=0000abcd t=2345 panel=50 version=2.11.13 reset=1 screen=10 gap=501 radio=1 config=0 heap=80 min=70 psram=99 lost=2 cut=1\n")==0);
 assert(out.find("HZSC/1 ELF run=0000abcd ELF file SHA256: ab")!=std::string::npos);
 assert(out.find("HZSC/1 UPTIME run=0000abcd seconds=1800 i2c=3 failed=0 blocked=0\n")!=std::string::npos);
 assert(out.find("HZSC/1 IDLE run=0000abcd t=2345 loops=0 sleep=0 touch=0 wake=0 bat=0 clock=0 dir=0 same=0 presence=0\n")!=std::string::npos);
 assert(out.find("HZSC/1 BAT")==std::string::npos);
 out.clear();
 serviceView=nullptr;
 diagnosticSnapshot();
 assert(out.find("HZSC/1 UPTIME")==std::string::npos);
 serviceView=&view;
 // A 128-byte FIFO may be smaller than the frame. The buffered UART still
 // accepts each complete response, including the one truncated input line.
 for(int i=0;i<15;++i)sendNextLogLine();
 std::string expected;
 for(int i=0;i<15;++i)expected += "HZSC/1 LOG a\n";
 assert(serviceUsb.sent == expected);
 sendNextLogLine();
 expected += "HZSC/1 LOG " + std::string(UartLogMirror::lineSize-1,'b') + "\n";
 assert(serviceUsb.sent == expected);
 sendNextLogLine();
 assert(serviceUsb.sent == expected);
 for(int i=0;i<105;++i){
   uartLog.write('z');uartLog.write('\n');
   sendNextLogLine();
   expected += "HZSC/1 LOG z\n";
 }
 uint32_t lost=0,cut=0;
 uartLog.losses(lost,cut);
 assert(lost==2 && cut==1 && serviceUsb.sent==expected);
 std::string batch=std::string(31,'x')+"\r\nsecond\n";
 Serial.calls=0; Serial.sent.clear();
 assert(uartLog.write(reinterpret_cast<const uint8_t*>(batch.data()),batch.size())==batch.size());
 assert(Serial.sent==batch && Serial.calls==2);
 sendNextLogLine();sendNextLogLine();
 assert(serviceUsb.sent==expected+"HZSC/1 LOG "+std::string(31,'x')+"\nHZSC/1 LOG second\n");
 auto push=[](std::string s){
   s+='\n';
   uartLog.write(reinterpret_cast<const uint8_t*>(s.data()),s.size());
 };
 // A full queue of ordinary rows must not evict ledger or error events.
 serviceUsb.sent.clear();
 for(const char *event: {"HZLEDGER change=credit","HZLEDGER change=debit","HZWP rx t=1 type=5","ERROR | fault"}){
   push(event);
   for(int i=0;i<500;++i)push("DEBUG | noise");
 }
 uartLog.losses(lost,cut);
 assert(lost==2+2004-16 && cut==1);
 sendLogBatch();
 assert(serviceUsb.sent=="HZSC/1 LOG HZLEDGER change=credit\nHZSC/1 LOG HZLEDGER change=debit\n"
                         "HZSC/1 LOG HZWP rx t=1 type=5\nHZSC/1 LOG ERROR | fault\nHZSC/1 LOGEND\n");
 for(int i=0;i<3;++i)sendLogBatch();
 serviceUsb.sent.clear();
 sendLogBatch();
 assert(serviceUsb.sent.empty());
 push("short");
 push(std::string(220,'y'));
 sendLogBatch();
 assert(serviceUsb.sent=="HZSC/1 LOG short\nHZSC/1 LOGEND\n");
 sendNextLogLine();
 assert(serviceUsb.sent=="HZSC/1 LOG short\nHZSC/1 LOGEND\nHZSC/1 LOG "+std::string(220,'y')+"\n");
 // Saturating all protected slots drops new noise and rotates on a new error.
 for(int i=0;i<16;++i)push("ERROR "+std::to_string(i));
 push("DEBUG");
 push("ERROR 16");
 serviceUsb.sent.clear();
 for(int i=1;i<=16;++i){
   sendNextLogLine();
   assert(serviceUsb.sent=="HZSC/1 LOG ERROR "+std::to_string(i)+"\n");
   serviceUsb.sent.clear();
 }
 uartLog.losses(lost,cut);
 assert(lost==2+2004-16+2 && cut==1);

}
''')

    def test_probe_reply_priority_and_deadline(self):
        # Compile the pinned ReliableRouter admission patch, including its local/PKI checks.
        admission = overlay.RELIABLE_PATCHES[1][1].decode()
        exercise(r"""
#include "horizon/HzWalletFlight.h"
#include "horizon/HzDossierIdentity.h"
#include <cassert>
using namespace HzWallet;
constexpr int meshtastic_MeshPacket_decoded_tag=2, meshtastic_PortNum_PRIVATE_APP=256,
    meshtastic_PortNum_TEXT_MESSAGE_APP=1, meshtastic_MeshPacket_Priority_BACKGROUND=10,
    meshtastic_MeshPacket_Priority_RELIABLE=70, meshtastic_MeshPacket_Priority_HIGH=100;
struct Packet {
    uint32_t id=42, from=11, to=22;
    int priority=0, which_payload_variant=2;
    bool pki_encrypted=true, want_ack=true;
    struct {
        unsigned portnum=256;
        struct { uint8_t bytes[128]{}; size_t size=0; } payload;
    } decoded;
};
struct GlobalPacketId { explicit GlobalPacketId(Packet*){} };
bool isBroadcast(uint32_t n) {return n==UINT32_MAX;}
bool isFromUs(Packet *p) {return p->from==11;}
uint32_t getFrom(Packet *p) {return p->from;}
constexpr uint32_t now=UINT32_MAX-10000;
namespace Time {uint32_t getMillis() {return now;}}
struct {void release(Packet*){}} packetPool;
constexpr int ERRNO_UNKNOWN=-1;
#define LOG_WARN(...) ((void)0)
int admit(Packet *p) {
""" + admission + r"""
    (void)key; (void)retransmitting;
    return p->priority;
}
int main() {
    for(auto kind : {Message::ProbeReply, Message::ProbeWithCommentReply}) {
        Packet p;
        WirePacket reply{kind,{},11,22,0};
        reply.id.bytes[0]=10;
        auto &data=p.decoded.payload;
        assert(encodeWire(reply,data.bytes,sizeof(data.bytes),data.size));
        p.from=33; assert(admit(&p)==0); // forwarded traffic keeps its class
        p.from=11; p.pki_encrypted=false; assert(admit(&p)==0);
        p.pki_encrypted=true; assert(admit(&p)==meshtastic_MeshPacket_Priority_HIGH);
        p.id=43; assert(admit(&p)==ERRNO_UNKNOWN);
        auto &f=flights();
        assert(f.pending(reply) && !f.expired(42,now+29999));
        f.started(42,now+20000);
        uint8_t left=4;
        assert(f.due(42,now+29999,true,8000,4,left).action==Flights::Action::Wait);
        assert(f.expired(42,now+30000)); // even a real retry cannot extend the deadline
        assert(f.due(42,now+30000,true,8000,4,left).action==Flights::Action::Retire);
        assert(left==4 && f.forget(42) && !f.pending(reply));
        p.id=44;
        assert(admit(&p)==meshtastic_MeshPacket_Priority_HIGH);
        assert(f.expired(44,now+79943) && f.forget(44));
    }
}
""")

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
    // The router takes one snapshot for the whole queue. A concurrent
    // driver start can be newer than that snapshot by the time due() runs.
    const auto priorLeft=left;
    auto race=f.due(1,1861999,false,8000,4,left);
    assert(race.action==A::Wait && race.delay && left==priorLeft);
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
    // Compare times straddling zero. A stale snapshot must not cancel a fresh probe.
    assert(f.due(4,UINT32_MAX,false,8000,4,left).action==A::Wait);
    assert(f.due(4,t+28999,false,8000,4,left).action==A::Wait);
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

    def test_scanner_packet_link(self):
        view = (ROOT / 'src/horizon/HorizonView.cpp').read_text(encoding="utf-8")
        def method(name):
            start = view.index("void HorizonView::" + name + "(")
            return view[start:view.index("\n}", start)+2]
        methods = "\n".join(method(n) for n in ('cancelRadioTools', 'startScan', 'stopScan', 'observeScan',
                                                'pollTools', 'handlePositionResponse'))
        fixture = (ROOT / 'tools/tests/fixtures/scanner.cpp').read_text(encoding="utf-8")
        # Compile the actual queue-owner hooks, not a second implementation.
        for token, before in (
                ('ROUTE', 'ErrorCode res = router->sendLocal'),
                ('ADMIT', 'printPacket("enqueue for send"'),
                ('FULL', 'if (res != ERRNO_OK)'),
                ('NOTIFY', 'case TRANSMIT_DELAY_COMPLETED:'),
                ('DISPATCH', 'startSend(txp);'),
                ('CLAIM', 'int res = iface->startTransmit'),
                ('FAILED', 'LOG_ERROR("startTransmit failed'),
                ('START', 'lastTxStart = Time::getMillis();')):
            patches = overlay.MESH_OWNER_PATCHES if token == 'ROUTE' else overlay.TX_DRIVER_PATCHES
            snippet, = (new.decode() for old, new, _ in patches if old.strip().startswith(before.encode()))
            fixture = fixture.replace('// @' + token + '@', snippet)
        exercise(fixture.replace('// @VIEW@', methods))


if __name__ == '__main__':
    unittest.main()
