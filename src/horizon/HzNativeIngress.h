#pragma once

#include "horizon/HzReplayWindow.h"
#include <array>
#include <stddef.h>
#include <stdint.h>

// Experimental contract, NOT an on-air header or an authenticated token.
// These fields must ALL be bound by the eventual verifier to the same packet.
struct HzNativeOpenedPacket {
    uint32_t source = 0;
    uint32_t destination = 0;
    uint64_t session = 0;
    uint64_t sequence = 0;
    size_t size = 0;
    std::array<uint8_t, 255> bytes{};
};

class IHzNativePacketVerifier {
  public:
    virtual ~IHzNativePacketVerifier() = default;
    // No production implementation exists. Returning true promises validated
    // framing/version, cryptographic authenticity and full metadata/content
    // binding, including destination/protocol domain. CRC is NOT sufficient.
    // Output and input are borrowed only during this call: retain neither.
    // Must not throw, perform delivery, mutate replay/session policy or invoke
    // concurrent ingress. On failure the output is discarded in its entirety.
    virtual bool open(const uint8_t *frame, size_t size, HzNativeOpenedPacket &out) noexcept = 0;
};

// Single-owner local-unicast admission seam. No radio, codec, crypto, heap,
// clocks, storage, UI, relaying or ACK. In particular this is NOT a protected
// transport until a separately audited verifier and session lifecycle exist.
// All HzReplayWindow security preconditions apply. Authorize bindings out of
// band; never provision from an incoming packet. Reconstruction loses state.
// No concurrent/ISR calls; the busy latch only rejects synchronous re-entry,
// it is not a lock. Unauthenticated traffic can still consume verifier time.
template <size_t Capacity> class HzNativeIngress {
  public:
    enum class Result : uint8_t {
        Accepted, InvalidInput, InvalidLocalNode, Busy, AuthenticationFailed,
        InvalidOpenedPacket, WrongDestination, ReplayRejected
    };
    using Provision = typename HzReplayWindow<Capacity>::Provision;
    HzNativeIngress(uint32_t local, IHzNativePacketVerifier &verifier) : local_(local), verifier_(verifier) {}
    HzNativeIngress(const HzNativeIngress &) = delete;
    HzNativeIngress &operator=(const HzNativeIngress &) = delete;
    HzNativeIngress(HzNativeIngress &&) = delete;
    HzNativeIngress &operator=(HzNativeIngress &&) = delete;

    // Authorization is the caller's responsibility. Re-entry cannot provision
    // a peer from within an untrusted verifier call.
    bool provision(uint32_t peer, uint64_t session, Provision &result)
    {
        result = Provision::InvalidBinding;
        if (busy_ || !validNode(local_))
            return false;
        result = replay_.provision(peer, session);
        return result == Provision::Added || result == Provision::AlreadyBound;
    }

    // Output is entirely cleared on EVERY rejection. Input is snapshotted
    // before clearing output, so a caller may reuse output.bytes as input.
    // On Accepted the replay number is already consumed: downstream failure
    // cannot roll it back. This does not acknowledge or deliver the message.
    Result receive(const uint8_t *frame, size_t size, HzNativeOpenedPacket &output)
    {
        std::array<uint8_t, 255> snapshot{};
        const bool valid = frame && size > 0 && size <= snapshot.size();
        if (valid)
            for (size_t i = 0; i < size; ++i) snapshot[i] = frame[i];
        output = HzNativeOpenedPacket{};
        if (busy_) return Result::Busy;
        if (!validNode(local_)) return Result::InvalidLocalNode;
        if (!valid) return Result::InvalidInput;
        busy_ = true;
        HzNativeOpenedPacket opened;
        const bool authenticated = verifier_.open(snapshot.data(), size, opened);
        // Keep the latch through replay commit; verifier cannot alter bindings.
        Result result = Result::AuthenticationFailed;
        if (authenticated) {
            if (!validNode(opened.source) || !opened.session || !opened.sequence || opened.size > opened.bytes.size())
                result = Result::InvalidOpenedPacket;
            else if (opened.destination != local_)
                result = Result::WrongDestination;
            else if (replay_.acceptVerified(opened.source, opened.session, opened.sequence) !=
                     HzReplayWindow<Capacity>::Result::Accepted)
                result = Result::ReplayRejected;
            else {
                // Do not expose any verifier scratch bytes beyond payload size.
                for (size_t i = opened.size; i < opened.bytes.size(); ++i) opened.bytes[i] = 0;
                output = opened;
                result = Result::Accepted;
            }
        }
        busy_ = false;
        return result;
    }

  private:
    static bool validNode(uint32_t node) { return node && node != UINT32_MAX; }
    uint32_t local_;
    IHzNativePacketVerifier &verifier_;
    HzReplayWindow<Capacity> replay_;
    bool busy_ = false;
};
