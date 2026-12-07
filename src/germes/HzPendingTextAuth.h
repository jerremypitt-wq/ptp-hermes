#pragma once

#include <stddef.h>
#include <stdint.h>

// Transport-authenticated metadata for one live text packet. The key pointer
// is valid only for the synchronous onRadioText callback.
struct HzRxPacketAuth {
    bool signatureVerified = false;
    uint32_t packetId = 0;
    uint8_t portnum = 0;
    const uint8_t *senderPublicKey = nullptr;
    size_t senderPublicKeySize = 0;
};

// ViewController delivers packetReceived() and newMessage() synchronously,
// but through two callbacks. This small bridge binds the second callback to
// the exact packet observed by the first; a stale/nearby message cannot inherit
// authentication merely because its sender and channel happen to match.
class HzPendingTextAuth {
  public:
    static constexpr size_t kPublicKeySize = 32;

    void clear()
    {
        valid_ = false;
        payload_ = nullptr;
    }

    void capture(uint32_t from, uint32_t to, uint8_t channel, uint8_t portnum, uint32_t packetId,
                 const uint8_t *payload, bool signatureVerified, const uint8_t *senderPublicKey,
                 size_t senderPublicKeySize)
    {
        clear();
        if (!signatureVerified || !payload || !senderPublicKey || senderPublicKeySize != kPublicKeySize)
            return;
        from_ = from;
        to_ = to;
        channel_ = channel;
        portnum_ = portnum;
        packetId_ = packetId;
        payload_ = payload;
        for (size_t i = 0; i < kPublicKeySize; ++i)
            publicKey_[i] = senderPublicKey[i];
        valid_ = true;
    }

    HzRxPacketAuth consume(uint32_t from, uint32_t to, uint8_t channel, const char *text, bool restored)
    {
        HzRxPacketAuth result{};
        if (!restored && valid_ && text && from == from_ && to == to_ && channel == channel_ &&
            reinterpret_cast<const uint8_t *>(text) == payload_) {
            result.signatureVerified = true;
            result.packetId = packetId_;
            result.portnum = portnum_;
            result.senderPublicKey = publicKey_;
            result.senderPublicKeySize = kPublicKeySize;
        }
        clear();
        return result;
    }

  private:
    bool valid_ = false;
    uint32_t from_ = 0;
    uint32_t to_ = 0;
    uint32_t packetId_ = 0;
    uint8_t channel_ = 0;
    uint8_t portnum_ = 0;
    const uint8_t *payload_ = nullptr;
    uint8_t publicKey_[kPublicKeySize] = {};
};
