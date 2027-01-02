#pragma once
#include "horizon/HzContactDiscovery.h"
#include "horizon/HzWalletFlight.h"
#include "horizon/HzWalletPresence.h"
#include <mutex>

// PacketAPI supplies a fresh packet ID before admission. Only a validated
// Horizon announcement can opt out of Meshtastic's implicit broadcast ACK.
// This does not change flags on forwarded frames, chat, map or PKI packets.
namespace HzServiceTx {
class Queue {
    struct Frame {
        uint32_t id = 0;
        uint8_t channel = 0, hops = 0;
    };
    template <size_t N> struct Last {
        Frame frame{};
        size_t size = 0;
        uint8_t bytes[N]{};

        template <class Queued>
        bool accept(Frame next, const uint8_t *p, size_t n, Queued queued) {
            if (frame.id && frame.channel == next.channel && frame.hops == next.hops &&
                size == n && !memcmp(bytes, p, n) && queued(frame.id))
                return false;
            frame = next;
            size = n;
            memcpy(bytes, p, n);
            return true;
        }
    };
    struct Query {
        Frame frame{};
        uint32_t peer = 0, since = 0;
        HzWallet::TxId probe{};
        bool timed = false;
        const void *packet = nullptr; // identity only, never dereferenced
        bool valid(uint32_t now, const HzWallet::Flights::Probe &active) const {
            return uint32_t(now - since) < HzWallet::Flights::probeBudget &&
                   (!timed || (active.matches(probe, peer) && !active.aired));
        }
    };
    // Only the serialized ToRadio path writes entries. The TX task can
    // inspect a key deadline after dequeue. No task dereferences a saved pool address.
    Last<HzDossierIdentity::kPayloadMax> dossier_;
    Last<HzWallet::kPresenceWireSize> presence_;
    Last<HzContactDiscovery::capacity> contacts_[2];
    Query keys_[8]{};
    std::mutex keyLock_;

    template <class Queued>
    bool key(Frame next, const void *packet, uint32_t peer, uint32_t now, Queued queued) {
        const auto active = HzWallet::flights().probe();
        // Snapshot one slot at a time. A queue search and wallet callbacks
        // must never be made while holding the lock needed at TX start.
        Query *free = nullptr;
        for (auto &slot : keys_) {
            Query q;
            {
                std::lock_guard<std::mutex> guard(keyLock_);
                q = slot;
            }
            if (!q.frame.id) {
                free = &slot;
                continue;
            }
            const bool same = q.peer == peer && q.frame.channel == next.channel &&
                              q.frame.hops == next.hops && q.valid(now, active);
            if (!same && free) continue;
            if (!queued(q.frame.id)) free = &slot;
            else if (same) return false;
        }
        if (!free) return false;
        const bool timed = active.peer == peer && !active.aired;
        if (timed && active.expired(now)) return false;
        std::lock_guard<std::mutex> guard(keyLock_);
        *free = {next, peer, timed ? active.since : now, active.id, timed, packet};
        return true;
    }

  public:
    // Unknown or malformed envelopes keep their original reliability policy.
    template <class Packet, class Queued>
    bool admit(Packet &p, uint32_t now, Queued queued) {
        if (!p.id || p.from || p.to != UINT32_MAX || p.pki_encrypted ||
            p.which_payload_variant != meshtastic_MeshPacket_decoded_tag || p.decoded.want_response)
            return true;
        const auto &data = p.decoded.payload;
        const size_t n = data.size;
        if (!n || n > sizeof(data.bytes)) return true;
        const auto *b = data.bytes;
        const Frame next{p.id, uint8_t(p.channel), uint8_t(p.hop_limit)};
        if (p.decoded.portnum == meshtastic_PortNum_TEXT_MESSAGE_APP) {
            if (n <= HzDossierIdentity::kPrefixSize || n > HzDossierIdentity::kPayloadMax ||
                memcmp(b, HzDossierIdentity::kPrefix, HzDossierIdentity::kPrefixSize) || memchr(b, 0, n)) return true;
            char text[HzDossierIdentity::kPayloadMax + 1];
            memcpy(text, b, n);
            text[n] = 0;
            HzDossierIdentity::Beacon beacon;
            if (!HzDossierIdentity::decode(text, beacon)) return true;
            p.want_ack = false;
            return dossier_.accept(next, b, n, queued);
        }
        if (p.decoded.portnum != meshtastic_PortNum_PRIVATE_APP) return true;
        if (n == HzWallet::kKeyQuerySize) {
            const uint32_t peer = HzWallet::wireGet32(b + sizeof(HzWallet::kKeyQueryMagic));
            if (!HzWallet::isKeyQuery(b, n, peer)) return true;
            p.want_ack = false;
            return key(next, &p, peer, now, queued);
        }
        uint64_t economy;
        bool discover;
        if (HzWallet::decodePresence(b, n, economy, discover)) {
            p.want_ack = false;
            return presence_.accept(next, b, n, queued);
        }
        HzDossierIdentity::Beacon beacon;
        if (!HzContactDiscovery::decode(b, n, beacon)) return true;
        p.want_ack = false;
        return contacts_[b[3] == 'Q'].accept(next, b, n, queued);
    }

    // Called exactly once after dequeue, before any transmission. Retire
    // the marker even on success: the numeric ID may later be reused.
    bool takeExpired(const void *packet, uint32_t id, uint32_t now) {
        Query match{};
        {
            std::lock_guard<std::mutex> guard(keyLock_);
            for (auto &q : keys_) {
                if (q.frame.id != id || q.packet != packet) continue;
                match = q;
                q = {};
                break;
            }
        }
        return match.frame.id && !match.valid(now, HzWallet::flights().probe());
    }
};
inline Queue &queue() {
    static Queue instance;
    return instance;
}
} // namespace HzServiceTx
