#pragma once
#include "horizon/HzWalletWire.h"
#include <mutex>

namespace HzWallet {
// Live local unicast only. No financial state or payload is stored here.
// DeviceUI, PacketAPI and the driver may run on different tasks. No radio,
// filesystem, UI or logging callbacks while holding this lock. Never used in ISR.
class Flights {
  public:
    static constexpr uint32_t probeBudget = 30000;
    struct Probe {
        TxId id{};
        uint32_t peer = 0, since = 0;
        bool aired = false;
        bool matches(const TxId &key, uint32_t to) const {
            return peer && peer == to && sameId(id, key);
        }
        bool expired(uint32_t now) const { return uint32_t(now - since) >= probeBudget; }
    };
    enum class Admission { Accepted, Duplicate, Full, Expired };
    enum class Action { Normal, Wait, Retire };
    struct Decision {
        Action action = Action::Normal;
        uint32_t delay = 0;
    };
    static bool probing(Message phase) {
        return phase == Message::Probe || phase == Message::ProbeWithComment;
    }
    static bool probeReply(Message phase) {
        return phase == Message::ProbeReply || phase == Message::ProbeWithCommentReply;
    }
    // A reply completes the peer's timed probe. Use the same FIFO class as
    // chat and transaction completions, below transport ACKs. Requests stay reliable.
    static bool finishing(Message phase) {
        return probeReply(phase) || phase == Message::Commit || phase == Message::Receipt || phase == Message::FinalAck ||
               phase == Message::StatusQuery || phase == Message::Ready || phase == Message::Reject;
    }
    void open(const TxId &id, uint32_t peer, uint32_t now) {
        Guard guard(lock_);
        probe_ = {id, peer, now, false};
    }
    Probe probe() {
        Guard guard(lock_);
        return probe_;
    }
    void close(const TxId &id) {
        Guard guard(lock_);
        if (sameId(id, probe_.id)) probe_ = {};
    }
    bool pending(const WirePacket &p) {
        Guard guard(lock_);
        for (const auto &s : slots_) if (s.matches(p)) return true;
        return false;
    }
    Admission admit(const WirePacket &p, uint32_t packet, uint32_t now) {
        Guard guard(lock_);
        if (probing(p.type) && (!probe_.matches(p.id, p.receiver) || probe_.expired(now)))
            return Admission::Expired;
        Slot *empty = nullptr;
        for (auto &s : slots_) {
            if (s.matches(p) || (packet && s.packet == packet)) return Admission::Duplicate;
            if (!s.packet && !empty) empty = &s;
        }
        if (!empty || !packet) return Admission::Full;
        *empty = {p.id, p.receiver, packet, p.type, now, now};
        return Admission::Accepted;
    }
    bool expired(uint32_t packet, uint32_t now) {
        Guard guard(lock_);
        auto *s = find(packet);
        return s && obsolete(*s, now);
    }
    void started(uint32_t packet, uint32_t now) {
        Guard guard(lock_);
        auto *s = find(packet);
        if (!s) return;
        s->last = now;
        ++s->starts;
        s->misses = 0;
        if (probing(s->phase) && !probe_.aired && probe_.matches(s->id, s->peer) && !probe_.expired(now)) {
            probe_.since = now;
            probe_.aired = true;
        }
    }
    bool forget(uint32_t packet) {
        Guard guard(lock_);
        auto *s = find(packet);
        if (s) *s = {};
        return s != nullptr;
    }
    // Called when the router's retry deadline expires. Count real driver starts,
    // including the original. Never charge an eviction or a failed allocation.
    Decision due(uint32_t packet, uint32_t now, bool queued, uint32_t ackWait,
                 uint8_t initial, uint8_t &left) {
        Guard guard(lock_);
        auto *s = find(packet);
        // The router samples time before walking its queue. The radio can
        // start TX after that snapshot but before we acquire lock_. Resample
        // on the next pass before testing either probe expiry or ACK timeout.
        if (s && s->starts && int32_t(now - s->last) < 0)
            return {Action::Wait, 1};
        if (s && obsolete(*s, now)) return {Action::Retire, 0};
        if (queued) return {Action::Wait, 500};
        if (!s) return {};
        if (s->starts && uint32_t(now - s->last) < ackWait)
            return {Action::Wait, ackWait - uint32_t(now - s->last)};
        // Bound local congestion separately. Retiring a transport copy leaves
        // the durable HZWP recovery protocol in charge of unfinished work.
        if (s->accounted == s->starts && ++s->misses >= 3) return {Action::Retire, 0};
        s->accounted = s->starts;
        left = s->starts > initial ? 0 : uint8_t(initial + 1u - s->starts);
        return {};
    }

  private:
    struct Slot {
        TxId id{};
        uint32_t peer = 0, packet = 0;
        Message phase{};
        uint32_t admitted = 0, last = 0;
        uint8_t starts = 0, accounted = 0, misses = 0;
        bool matches(const WirePacket &p) const {
            if (!packet || peer != p.receiver || !sameId(id, p.id)) return false;
            return phase == p.type || (phase == Message::Commit && p.type == Message::StatusQuery);
        }
    };
    bool obsolete(const Slot &s, uint32_t now) const {
        // The peer started its timer before local admission. Never extend
        // this upper bound on a retry or tie it to our own outgoing probe.
        if (probeReply(s.phase)) return uint32_t(now - s.admitted) >= probeBudget;
        return probing(s.phase) && (!probe_.matches(s.id, s.peer) || probe_.expired(now));
    }
    Slot *find(uint32_t packet) {
        if (packet) for (auto &s : slots_) if (s.packet == packet) return &s;
        return nullptr;
    }
    using Guard = std::lock_guard<std::mutex>;
    std::mutex lock_;
    Slot slots_[16]{};
    Probe probe_{};
};
inline Flights &flights() {
    static Flights f;
    return f;
}
} // namespace HzWallet
