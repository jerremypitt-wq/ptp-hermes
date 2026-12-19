// Compile the real view callbacks against deterministic NodeDB and radio doubles.
#include "horizon/HzWalletKeyExchange.h"
#include "horizon/HzWalletPresence.h"
#include "horizon/HzWalletProtocol.h"
#include "horizon/HzWalletRetry.h"
#include "horizon/HzWalletStore.h"
#include "horizon/HzWalletUXPolicy.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#define HORIZON_ENABLE_MESHTASTIC_AUTH_CONTEXT
#define ARDUINO_ARCH_ESP32
#define ILOG_INFO(...) do { if (false) std::printf(__VA_ARGS__); } while (0)
#define ILOG_WARN(...) ILOG_INFO(__VA_ARGS__)
static uint32_t tick;
static uint32_t millis() { return tick; }
static void esp_fill_random(uint8_t *p, size_t n) { static int seq=0; memset(p,++seq,n); }
constexpr int c_max_channels=8;
struct HorizonConfig {
    bool walletEnabled=true;
    uint8_t generalCh=2;
    const char *userPin="1234", *masterPin="";
    static HorizonConfig &instance() { static HorizonConfig cfg; return cfg; }
};
namespace HzWallet {
struct TestWallet:DurableState {
    Ledger l{*this};
    Protocol proto{l};
    TestWallet() {
        State s; s.owner=11; s.balance=500; s.entries.resize(16);
        assert(l.load(s));
    }
    Write commit(const State &) noexcept override {return Write::Durable;}
    BootResult openRadio(uint32_t) {return BootResult::Ready;}
    Ledger &ledger(){return l;}
    Protocol &protocol(){return proto;}
    Result reserveProbe(const TxId &id,uint32_t peer,uint64_t amount,const Comment &comment) {
        return l.prepareOutgoing(id,peer,amount,comment,true);
    }
    Result cancelProbes(){return l.cancelProbes();}
};
TestWallet &runtime(){static TestWallet w; return w;}
}
struct meshtastic_NodeInfoLite_public_key_t {size_t size; uint8_t bytes[32];};
struct Database {
    bool known=false, verified=false;
    bool copyPublicKeyAuthoritative(uint32_t n, meshtastic_NodeInfoLite_public_key_t &k) {
        assert(n==22); k.size=32; k.bytes[0]=42; return known;
    }
    bool isVerifiedSignerForKey(uint32_t n, const uint8_t *k){return n==22 && k[0]==42 && verified;}
} db;
enum class HzTxResult { Rejected, Queued };
struct Radio {
    int queries=0,probes=0, recovery=0;
    HzWallet::TxId expected{};
    bool broadcastPrivatePayload(uint8_t ch,uint8_t,const uint8_t *p,size_t size){
        assert(ch==2 && HzWallet::isKeyQuery(p,size,22) && size==9);
        ++queries;return true;
    }
    HzTxResult sendPrivatePayload(uint32_t n,uint8_t ch,uint8_t,const uint8_t *p,size_t size) {
        assert(n==22 && ch==2 && db.known && db.verified);
        HzWallet::WirePacket frame;
        assert(HzWallet::decodeWire(p,size,frame) && HzWallet::sameId(frame.id,expected));
        if (frame.type==HzWallet::Message::StatusQuery) {
            assert(frame.amount==5);
            ++recovery;
            return HzTxResult::Queued;
        }
        assert(frame.type==HzWallet::Message::Probe && !frame.amount);
        ++probes;
        assert(HzWallet::flights().admit(frame,probes,tick)==HzWallet::Flights::Admission::Accepted);
        return HzTxResult::Queued;
    }
} radio;
struct UI {const char *last=""; void toast(const char *text){last=text;}} screen;
struct HorizonView {
    Database *nodeDB=&db;
    Radio *radioTx=&radio;
    UI *ui=&screen;
    uint32_t ownNode=11,lastWalletKeyQueryMs=0,lastWalletRetryMs=0;
    uint8_t nodeHopLimit(uint32_t){return 1;}
    bool radioConnected(){return true;}
    size_t walletRetryCursor=0;
    HzWallet::RetryWindow walletRetryWindow;
    HzWallet::PinGate walletPinGate;
    // @REQUEST@
    bool walletPeerVerified(uint32_t) const;
    void requestWalletKey(uint32_t,uint8_t,uint32_t);
    bool queueWalletPacket(const HzWallet::WirePacket&,uint8_t);
    const char *requestWalletTransfer(uint32_t,uint64_t,const char*,const HzWallet::Comment&,bool&);
    void walletRecoverTick(uint32_t);
};
// @CALLBACKS@
int main() {
    HorizonView view;
    auto &ledger=HzWallet::runtime().ledger();
    tick=UINT32_MAX-4000;
    bool accepted=false;
    auto &pressure = HzWallet::queuePressure();
    pressure.observe(tick, 0, 16);
    const auto busy = view.requestWalletTransfer(22,5,"1234",{},accepted);
    assert(!accepted && std::strstr(busy, "Очередь") && !ledger.reserved());
    assert(!radio.queries && !radio.probes);
    pressure.observe(tick, 1, 16);
    assert(pressure.defer(tick+4999) && !pressure.defer(tick+5000));
    pressure.observe(tick, 0, 16);
    pressure.observe(tick, 17, 16);
    assert(pressure.defer(tick));
    pressure.observe(tick, 3, 16);
    assert(!pressure.defer(tick));
    view.requestWalletTransfer(22,5,"wrong",{},accepted);
    assert(!accepted && !ledger.reserved() && !radio.queries && !radio.probes);
    view.requestWalletTransfer(22,5,"1234",{},accepted);
    assert(accepted && ledger.reserved()==5 && radio.queries==1 && !radio.probes);
    db.known=true; // an unverified key alone must never suffice
    for(int i=1;i<=30;++i) view.walletRecoverTick(tick+=1000);
    assert(radio.queries==3 && !radio.probes && !ledger.reserved() && ledger.state().balance==500);
    assert(std::strstr(screen.last,"Ключ"));
    view.requestWalletTransfer(22,5,"1234",{},accepted);
    assert(accepted && radio.queries==4);
    radio.expected=view.walletRequest.id;
    db.verified=true;
    view.walletRecoverTick(tick+=1000);
    assert(radio.probes==1 && ledger.reserved()==5);
    view.walletRecoverTick(tick+=1000);
    assert(radio.probes==1);
    // Delayed first radio start gets a separate response window, without a second queued copy.
    view.walletRecoverTick(tick+=22000);
    assert(radio.probes==1 && ledger.reserved()==5);
    HzWallet::flights().started(1,tick);
    view.walletRecoverTick(tick+=6000);
    assert(view.walletRequest.aired && ledger.reserved()==5 && radio.probes==1);
    view.walletRecoverTick(tick+=24000);
    assert(HzWallet::flights().expired(1,tick));
    HzWallet::flights().forget(1);
    assert(!ledger.reserved() && ledger.state().balance==500);
    assert(std::strstr(screen.last,"Нет ответа"));
    memset(radio.expected.bytes,3,sizeof(radio.expected.bytes));
    view.requestWalletTransfer(22,5,"1234",{},accepted);
    assert(accepted && radio.queries==4 && radio.probes==2);
    assert(ledger.confirmProbe(view.walletRequest.id)==HzWallet::Result::Ok);
    view.walletRequest={};
    const auto before=ledger.state().sequence;
    const auto message=view.requestWalletTransfer(22,5,"1234",{},accepted);
    assert(!accepted && std::strstr(message,"уже") && ledger.reserved()==5);
    assert(ledger.state().sequence==before && radio.probes==2);
    // Defer PREPARE without unlocking the funds. A later uncertain
    // COMMIT still needs its status query even with another low sample.
    tick+=5000;
    pressure.observe(tick, 1, 16);
    view.walletRecoverTick(tick);
    assert(!radio.recovery && radio.probes==2 && ledger.reserved()==5);
    assert(ledger.markReady(radio.expected)==HzWallet::Result::Ok);
    tick+=5000;
    pressure.observe(tick, 1, 16);
    view.walletRecoverTick(tick);
    assert(radio.recovery==1 && ledger.reserved()==5);
}
