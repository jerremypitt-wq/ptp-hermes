#pragma once
#include <cstdint>
#include <mutex>

namespace HzScan {
// A scanner request goes through two queues. Only the mesh task touches
// txQueue. DeviceUI revokes permission by ID, never by freeing a packet.
class Flight {
  public:
    static constexpr uint32_t queueMs = 30000;
    enum class Phase { Idle, Queued, Starting, Aired };
    struct State {
        Phase phase = Phase::Idle;
        uint32_t since = 0;
    };
    enum class Action { Other, Start, Drop };

    // Reserve BEFORE PacketClient::send: PacketAPI can run on the other CPU.
    bool open(uint32_t id, uint32_t peer, uint32_t now) {
        Guard guard(lock_);
        if (!id || !peer || active_ || id == radio_.id) return false;
        for (const auto &p : recent_) if (p.id == id) return false;
        active_ = id;
        state_ = {Phase::Queued, now};
        recent_[next_] = {id, peer};
        return true;
    }
    void submitted(bool accepted) {
        Guard guard(lock_);
        if (accepted) next_ = (next_ + 1) % capacity;
        else recent_[next_] = {}; // rejected sends cannot age out an earlier ID
    }
    void close(uint32_t id) {
        Guard guard(lock_);
        if (id == active_) active_ = 0;
    }
    State observe(uint32_t id, uint32_t now) {
        Guard guard(lock_);
        expire(now);
        return active_ && id == active_ ? state_ : State{};
    }

    // MeshService validates POSITION_APP, want_response, !want_ack and
    // zero hops before Router encrypts the packet in place. Never inspect
    // the encrypted union or infer ownership from an ID alone.
    void identify(const void *packet, uint32_t id, uint32_t peer) {
        Guard guard(lock_);
        for (auto &p : recent_) {
            if (id && peer && p.id == id && p.peer == peer) {
                p.peer = 0;
                routing_ = {packet, id, 0, peer};
                break;
            }
        }
    }
    void routed(uint32_t id) {
        Guard guard(lock_);
        if (id && routing_.id == id) {
            if (active_ == id && state_.phase == Phase::Queued && radio_.id != id)
                active_ = 0; // Router rejected before driver admission
            routing_ = {};
        }
    }
    template <class Packet> bool admit(const Packet *p, uint32_t now) {
        Guard guard(lock_);
        // A higher-priority packet may have evicted the old pool object.
        if (p == radio_.packet) releaseRadio();
        if (!routing_.matches(p)) return true;
        expire(now);
        if (active_ != p->id || radio_.id) return false;
        radio_ = {p, p->id, p->from, p->to};
        return true;
    }
    template <class Packet> void failed(const Packet *p) {
        Guard guard(lock_);
        if (radio_.matches(p)) releaseRadio();
    }
    // Called on the driver task before inspecting the front of txQueue.
    // Never invoke radio hooks, logging or hardware while holding lock_.
    template <class Queue> auto stale(Queue &queue, uint32_t now) -> decltype(queue.getFront()) {
        Slot old;
        {
            Guard guard(lock_);
            expire(now);
            if (!radio_.id || active_ == radio_.id) return nullptr;
            old = radio_;
        }
        auto *p = queue.getPacketFromQueue(old.from, old.id);
        // A different packet with the same sender and ID may precede us.
        // Leave it alone and retain our guard until our own dequeue.
        if (p && !old.matches(p)) return nullptr;
        Guard guard(lock_);
        if (radio_.id != old.id) return nullptr;
        radio_ = {};
        return p;
    }
    // The final hand-off to startTransmit wins or loses atomically against
    // close(). Never interrupt a start already handed to the hardware.
    template <class Packet> Action claim(const Packet *p, uint32_t now) {
        Guard guard(lock_);
        if (!radio_.matches(p)) return Action::Other;
        radio_ = {};
        expire(now);
        if (active_ != p->id) return Action::Drop;
        state_.phase = Phase::Starting;
        return Action::Start;
    }
    void started(uint32_t id, uint32_t now) {
        Guard guard(lock_);
        if (id == active_ && state_.phase == Phase::Starting)
            state_ = {Phase::Aired, now};
    }

  private:
    struct Slot {
        const void *packet = nullptr; // identity only, never dereferenced
        uint32_t id = 0, from = 0, peer = 0;
        template <class Packet> bool matches(const Packet *p) const {
            return packet == p && id == p->id && peer == p->to;
        }
    };
    void releaseRadio() {
        if (active_ == radio_.id) active_ = 0;
        radio_ = {};
    }
    void expire(uint32_t now) {
        if (active_ && state_.phase == Phase::Queued && int32_t(now - state_.since) >= int32_t(queueMs))
            active_ = 0;
    }
    using Guard = std::lock_guard<std::mutex>;
    std::mutex lock_;
    uint32_t active_ = 0;
    State state_{};
    Slot routing_{}, radio_{};
    // Pinned PacketClient FIFO (f77bb70): at most 25 queued, one in
    // receivePacket(), one reservation. IDs lost before sendToMesh (e.g.
    // pool exhaustion) age out without ever evicting an in-flight packet.
    static constexpr uint8_t capacity = 25 + 2;
    struct Request { uint32_t id, peer; } recent_[capacity]{};
    uint8_t next_ = 0;
};
inline Flight &flight() {
    static Flight f;
    return f;
}
} // namespace HzScan
