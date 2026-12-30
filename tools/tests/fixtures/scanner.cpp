#define HORIZON_PACKET_LINK
#include "horizon/HzScanFlight.h"
#include <cassert>
#include <cstdint>
#include <vector>
#define ILOG_INFO(...) ((void)0)
uint32_t clockMs = UINT32_MAX-23000;
uint32_t millis() { return clockMs; }
constexpr uint32_t kScanIntervalMs = 2500, kTraceTimeoutMs = 20000;
constexpr uint8_t kScanCount = 8;
struct ResponseHandler {
    enum Kind {PositionRequest};
    uint32_t next = 0, live = 0;
    uint32_t addRequest(uint32_t, Kind, void *, void *) {
        assert(!live);
        return live = ++next;
    }
    void removeRequest(uint32_t id) { assert(id && live == id); live = 0; }
};
struct HorizonView {
    ResponseHandler requests;
    struct Store {
        bool takeRewritePending() { return false; }
        void flushDeliveryUpdates() {}
        void setRewritePending() {}
    } store;
    struct Controller {
        unsigned count = 0;
        bool available = true;
        bool requestPosition(uint32_t, int, uint32_t id) {
            assert(id);
            ++count;
            return available;
        }
    } radio, *controller = &radio;
    bool online = true, toolsDirty = false, scanRunning = false, scanGot = false, scanDirect = false;
    bool traceRunning = false, traceFail = false;
    uint32_t scanNode = 0, scanReq = 0, scanNextMs = 0, traceReq = 0, traceStartMs = 0;
    uint32_t lastMsgRewriteMs = 0;
    uint8_t scanWant = 0, scanCount = 0;
    bool scanAired = false;
    void observeScan(uint32_t);
    int32_t scanRssi = 0;
    float scanSnr = 0;
    struct {void expire(uint32_t) {}} poiRefresh;
    struct {bool empty() {return true;}} poiRx_;
    int nodeChannel(uint32_t) { return 0; }
    bool radioConnected() const { return online; }
    void expirePendingTexts(uint32_t) {}
    void startScan(uint32_t);
    void stopScan();
    void stopTrace() {}
    void purgePoiRx(uint32_t) {}
    void handlePositionResponse(uint32_t,uint32_t,int32_t,float,bool);
    void cancelRadioTools();
    void pollTools();
};
// @VIEW@

namespace Time { uint32_t getMillis() { return clockMs; } }
using ErrorCode = int;
constexpr int ERRNO_OK = 0, ERRNO_UNKNOWN = -1, RX_SRC_USER = 1, TRANSMIT_DELAY_COMPLETED = 2;
constexpr int meshtastic_MeshPacket_decoded_tag = 3, meshtastic_PortNum_POSITION_APP = 4;
constexpr int meshtastic_PowerMon_State_Lora_TXOn = 0;
#define LOG_INFO(...) ((void)0)
#define LOG_ERROR(...) ((void)0)
#define printPacket(...) ((void)0)
struct Packet {
    uint32_t id, from = 11, to = 17;
    int which_payload_variant = meshtastic_MeshPacket_decoded_tag;
    struct Data {int portnum = meshtastic_PortNum_POSITION_APP; bool want_response = true;} decoded{};
    bool want_ack = false, hop_limit = false, released = false;
};
struct Driver {
    struct Queue {
        std::vector<Packet *> packets;
        Packet *getFront() { return packets.empty() ? nullptr : packets.front(); }
        Packet *getPacketFromQueue(uint32_t from, uint32_t id) {
            for (auto *p : packets) if (p->id == id && p->from == from) return p;
            return nullptr;
        }
    } txQueue;
    struct Pool {
        void release(Packet *p) { assert(!p->released); p->released = true; }
    } packetPool;
    struct RadioTxHooks {
        static void packetReleased(Driver *d, Packet *p) {
            assert(!p->released && !d->sendingPacket);
            ++d->releases;
        }
    };
    struct Power {void clearState(int) {}} power, *powerMon = &power;
    HorizonView *view;
    unsigned starts = 0, timers = 0, receives = 0, releases = 0;
    uint32_t lastTxStart = 0;
    bool full = false, cancelDuringSetup = false, restartDuringTx = false, fail = false;
    Packet *sendingPacket = nullptr;
    explicit Driver(HorizonView &v) : view(&v) {}
    void setTransmitDelay() { ++timers; }
    void startReceive() { ++receives; }
    void cancelSending(uint32_t from, uint32_t id) {
        auto &q = txQueue.packets;
        for (auto it=q.begin(); it!=q.end(); ++it) {
            auto *p = *it;
            if (p->from != from || p->id != id) continue;
            q.erase(it);
            RadioTxHooks::packetReleased(this, p);
            packetPool.release(p);
            return;
        }
        assert(false);
    }
    int route(Packet *p, int src = RX_SRC_USER) {
        auto *router = this;
        const auto mesh_packet_id = p->id;
        // @ROUTE@
        return res;
    }
    int sendLocal(Packet *p, int) {
        // @ADMIT@
        int res = full ? ERRNO_UNKNOWN : ERRNO_OK;
        // @FULL@
            packetPool.release(p);
            return res;
        }
        txQueue.packets.push_back(p);
        return res;
    }
    void dispatch() {
        switch (TRANSMIT_DELAY_COMPLETED) {
        // @NOTIFY@
        if (auto *txp = txQueue.getFront()) {
            txQueue.packets.erase(txQueue.packets.begin());
            // @DISPATCH@
        }
        }
    }
    int startTransmit(uint8_t *, size_t) {
        if (fail) return -1;
        ++starts;
        if (restartDuringTx) {
            view->startScan(17);
            view->pollTools();
        }
        return 0;
    }
    bool startSend(Packet *txp) {
        sendingPacket = txp;
        auto *iface = this;
        int radioBuffer = 0, numbytes = 0;
        if (cancelDuringSetup) view->stopScan();
        // @CLAIM@
        if (res) {
            // @FAILED@
        } else {
            // @START@
        }
        sendingPacket = nullptr;
        packetPool.release(txp);
        return !res;
    }
};

int main() {
    HorizonView v;
    Driver d(v);
    v.startScan(17);
    v.pollTools();
    const auto first = v.scanReq;
    Packet before{first};
    assert(!d.route(&before));
    for (unsigned i = 0; i < 10; ++i) {
        clockMs += 2500;
        v.pollTools();
        assert(v.scanRunning && v.scanReq == first && v.radio.count == 1);
    }
    v.stopScan();
    clockMs += 5000;
    d.dispatch();
    assert(!v.requests.live && !d.starts && before.released && d.releases == 1);

    // At 29.999 s the request can still start. The response window is
    // measured from that instant, including when RX beats the UI tick.
    clockMs = UINT32_MAX-29998;
    v.startScan(17);
    v.pollTools();
    Packet fresh{v.scanReq};
    assert(!d.route(&fresh));
    clockMs += 29999;
    v.handlePositionResponse(17, fresh.id, -50, 1, true);
    assert(!v.scanGot && !v.scanCount);
    d.dispatch();
    assert(d.starts == 1 && d.lastTxStart == 0);
    clockMs += 2499;
    v.handlePositionResponse(17, first, -80, 1, false);
    v.handlePositionResponse(18, fresh.id, -80, 1, false);
    assert(!v.scanGot);
    v.handlePositionResponse(17, fresh.id, -60, 1, true);
    v.pollTools();
    assert(v.scanGot && v.scanRssi == -60 && v.scanCount == 1 && !v.scanReq);
    ++clockMs;
    v.pollTools();
    Packet second{v.scanReq};
    assert(second.id && !d.route(&second));
    d.dispatch();
    clockMs += 2500;
    v.handlePositionResponse(17, second.id, -90, 1, false);
    assert(v.scanRssi == -60 && v.scanCount == 2);
    v.startScan(17);
    v.pollTools();
    v.handlePositionResponse(17, second.id, -90, 1, false);
    assert(!v.scanGot);
    Packet expired{v.scanReq};
    assert(!d.route(&expired));
    clockMs += 30000;
    d.dispatch(); // deadline without a UI tick
    v.pollTools();
    assert(!v.scanRunning && !v.scanCount && expired.released && d.starts == 2);

    // Cancel after dequeue, while the chip is being configured.
    v.startScan(17);
    v.pollTools();
    Packet setup{v.scanReq};
    assert(!d.route(&setup));
    d.cancelDuringSetup = true;
    d.dispatch();
    d.cancelDuringSetup = false;
    assert(setup.released && d.timers == 1 && d.receives == 1 && d.starts == 2);

    // Supersession while still in PacketAPI, full queue, then a late
    // arrival on a different network. Unrelated frames keep flowing.
    v.startScan(17);
    v.pollTools();
    Packet deferred{v.scanReq};
    v.startScan(17);
    v.pollTools();
    Packet active{v.scanReq};
    assert(d.route(&deferred) == ERRNO_UNKNOWN && deferred.released);
    d.full = true;
    assert(d.route(&active) == ERRNO_UNKNOWN && active.released);
    d.full = false;
    v.pollTools();
    assert(!v.scanRunning && !v.requests.live);
    v.startScan(17);
    v.pollTools();
    Packet offline{v.scanReq};
    v.online = false;
    v.pollTools();
    v.online = true;
    Packet dm{offline.id}, wallet{offline.id}, relay{offline.id};
    dm.decoded.portnum = 1;
    wallet.decoded.portnum = 256;
    relay.from = 8;
    assert(!d.route(&dm) && !d.route(&wallet) && !d.route(&relay, 0));
    offline.from = 99;
    assert(d.route(&offline) == ERRNO_UNKNOWN);
    d.dispatch(); d.dispatch(); d.dispatch();
    assert(d.starts == 5 && dm.released && wallet.released && relay.released);

    v.startScan(17);
    v.pollTools();
    Packet failed{v.scanReq};
    assert(!d.route(&failed));
    d.fail = true;
    d.dispatch();
    v.pollTools();
    assert(!v.scanRunning && !v.scanCount && failed.released);
    d.fail = false;

    // A cancelled RF packet never leaves a second scanner entry, even
    // if the replacement arrives before the delay notification.
    v.startScan(17);
    v.pollTools();
    Packet older{v.scanReq};
    assert(!d.route(&older));
    v.startScan(17);
    v.pollTools();
    Packet latest{v.scanReq};
    assert(!d.route(&latest) && older.released && d.txQueue.packets.size() == 1);
    v.cancelRadioTools();
    d.dispatch();
    assert(latest.released && d.starts == 5);

    // Let an already-starting packet finish. Its start callback and a
    // late reply must not arm or complete the replacement's window.
    v.startScan(17); v.pollTools();
    Packet inflight{v.scanReq};
    assert(!d.route(&inflight));
    d.restartDuringTx = true;
    d.dispatch();
    d.restartDuringTx = false;
    v.pollTools();
    v.handlePositionResponse(17, inflight.id, -80, 1, false);
    v.handlePositionResponse(17, v.scanReq, -80, 1, false);
    assert(inflight.released && d.starts == 6 && v.scanRunning && !v.scanCount && !v.scanGot);

    // Same local ID and destination, but the queue owns two different
    // pool objects. Retire only the scanner object.
    Packet text{v.scanReq}, scanner{v.scanReq};
    text.decoded.portnum = 1;
    assert(!d.route(&text) && !d.route(&scanner));
    v.stopScan();
    d.dispatch(); d.dispatch();
    assert(d.starts == 7 && text.released && scanner.released);

    // Priority eviction can recycle the same pool object without a
    // packetReleased() callback. Its new owner is unrelated.
    v.startScan(17); v.pollTools();
    Packet reused{v.scanReq};
    assert(!d.route(&reused));
    d.txQueue.packets.clear();
    reused.decoded.portnum = 256;
    assert(!d.route(&reused));
    v.pollTools();
    d.dispatch();
    assert(!v.scanRunning && reused.released && d.starts == 8);

    // Pinned FIFO capacity + one request currently being processed.
    // Rejected submissions cannot evict their cancellation records.
    uint32_t pending[26];
    for (auto &id : pending) {
        v.startScan(17);
        v.pollTools();
        id = v.scanReq;
        v.stopScan();
    }
    v.radio.available = false;
    for (int i=0; i<100; ++i) {
        v.startScan(17); v.pollTools();
        assert(!v.scanRunning && !v.requests.live);
    }
    for (auto id : pending) {
        Packet p{id};
        assert(d.route(&p) == ERRNO_UNKNOWN && p.released);
    }
    v.radio.available = true;
    v.startScan(17); v.pollTools();
    clockMs += 30000;
    v.pollTools(); // no packet ever reached MeshService
    assert(!v.scanRunning && !v.requests.live);

    // Every round, including the eighth, gets a full post-TX window.
    v.startScan(17);
    for (unsigned i=0; i<kScanCount; ++i) {
        v.pollTools();
        Packet p{v.scanReq};
        assert(p.id && !d.route(&p));
        clockMs += 7100;
        d.dispatch();
        clockMs += 2499;
        v.pollTools();
        assert(v.scanRunning && v.scanCount == i+1 && v.scanReq == p.id);
        ++clockMs;
    }
    v.pollTools();
    assert(!v.scanRunning && !v.requests.live && v.scanCount == kScanCount);
}
