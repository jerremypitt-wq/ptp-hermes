#pragma once

// Bounded, allocation-free HZSC/2 frame codec shared by firmware and host
// test vectors. CRC32 detects transport corruption; it is not authentication.
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace HzUsbServiceProtocol {

static const uint8_t VERSION = 2;
static const uint8_t REQUEST = 1;
static const uint8_t RESPONSE = 2;
static const uint8_t EVENT = 3;
static const size_t MAX_PAYLOAD = 1024;
static const size_t HEADER_SIZE = 12;
static const size_t CRC_SIZE = 4;
static const size_t MAX_FRAME_SIZE = HEADER_SIZE + MAX_PAYLOAD + CRC_SIZE;

struct Frame {
    uint8_t kind;
    uint16_t command;
    uint16_t sequence;
    uint16_t payloadLength;
    uint8_t payload[MAX_PAYLOAD];

    Frame() : kind(0), command(0), sequence(0), payloadLength(0)
    {
        memset(payload, 0, sizeof(payload));
    }
};

inline bool validKind(uint8_t kind)
{
    return kind == REQUEST || kind == RESPONSE || kind == EVENT;
}

inline bool validSequence(uint8_t kind, uint16_t sequence)
{
    return kind == EVENT ? sequence == 0 : sequence != 0;
}

inline uint16_t read16(const uint8_t *p)
{
    return static_cast<uint16_t>(p[0]) |
           static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t read32(const uint8_t *p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline void write16(uint8_t *p, uint16_t value)
{
    p[0] = static_cast<uint8_t>(value & 0xFFu);
    p[1] = static_cast<uint8_t>((value >> 8) & 0xFFu);
}

inline void write32(uint8_t *p, uint32_t value)
{
    p[0] = static_cast<uint8_t>(value & 0xFFu);
    p[1] = static_cast<uint8_t>((value >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((value >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((value >> 24) & 0xFFu);
}

inline uint32_t crc32(const uint8_t *header, size_t headerLength,
                      const uint8_t *payload, size_t payloadLength)
{
    uint32_t crc = 0xFFFFFFFFu;
    const uint8_t *parts[2] = {header, payload};
    const size_t lengths[2] = {headerLength, payloadLength};
    for (size_t part = 0; part < 2; ++part) {
        for (size_t i = 0; i < lengths[part]; ++i) {
            crc ^= parts[part][i];
            for (uint8_t bit = 0; bit < 8; ++bit)
                crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

// Return encoded byte count, or zero when the frame or destination is invalid.
inline size_t encode(const Frame &frame, uint8_t *out, size_t capacity)
{
    if (!out || !validKind(frame.kind) ||
        !validSequence(frame.kind, frame.sequence) ||
        frame.payloadLength > MAX_PAYLOAD)
        return 0;
    const size_t total = HEADER_SIZE + frame.payloadLength + CRC_SIZE;
    if (capacity < total)
        return 0;

    out[0] = 'H'; out[1] = 'Z'; out[2] = 'S'; out[3] = 'C';
    out[4] = VERSION;
    out[5] = frame.kind;
    write16(out + 6, frame.command);
    write16(out + 8, frame.sequence);
    write16(out + 10, frame.payloadLength);
    if (frame.payloadLength)
        memcpy(out + HEADER_SIZE, frame.payload, frame.payloadLength);
    const uint32_t checksum = crc32(out + 4, HEADER_SIZE - 4,
                                    out + HEADER_SIZE, frame.payloadLength);
    write32(out + HEADER_SIZE + frame.payloadLength, checksum);
    return total;
}

// Decode exactly one frame. The output remains untouched on every failure.
inline bool decode(const uint8_t *data, size_t length, Frame &out)
{
    if (!data || length < HEADER_SIZE + CRC_SIZE)
        return false;
    if (data[0] != 'H' || data[1] != 'Z' || data[2] != 'S' || data[3] != 'C' ||
        data[4] != VERSION || !validKind(data[5]))
        return false;

    const uint16_t sequence = read16(data + 8);
    const uint16_t payloadLength = read16(data + 10);
    if (!validSequence(data[5], sequence) || payloadLength > MAX_PAYLOAD)
        return false;
    const size_t expectedLength = HEADER_SIZE + payloadLength + CRC_SIZE;
    if (length != expectedLength)
        return false;

    const uint32_t expectedCrc = crc32(data + 4, HEADER_SIZE - 4,
                                       data + HEADER_SIZE, payloadLength);
    if (read32(data + HEADER_SIZE + payloadLength) != expectedCrc)
        return false;

    Frame candidate;
    candidate.kind = data[5];
    candidate.command = read16(data + 6);
    candidate.sequence = sequence;
    candidate.payloadLength = payloadLength;
    if (payloadLength)
        memcpy(candidate.payload, data + HEADER_SIZE, payloadLength);
    out = candidate;
    return true;
}

class Parser {
  public:
    // Feed one byte at a time. Returns true exactly when one valid frame is
    // completed. This API makes input consumption explicit and cannot lose
    // frames when several arrive back-to-back on the USB stream.
    bool feed(uint8_t byte, Frame &out)
    {
        if (buffered_ >= sizeof(buffer_))
            discardPrefix(1);
        buffer_[buffered_++] = byte;

        for (;;) {
            const size_t start = findMagic();
            if (start == kNoMagic) {
                keepPossibleMagicPrefix();
                return false;
            }
            if (start)
                discardPrefix(start);
            if (buffered_ < HEADER_SIZE)
                return false;

            const uint8_t kind = buffer_[5];
            const uint16_t sequence = read16(buffer_ + 8);
            const uint16_t payloadLength = read16(buffer_ + 10);
            if (buffer_[4] != VERSION || !validKind(kind) ||
                !validSequence(kind, sequence) || payloadLength > MAX_PAYLOAD) {
                discardPrefix(1);
                continue;
            }

            const size_t frameLength = HEADER_SIZE + payloadLength + CRC_SIZE;
            if (buffered_ < frameLength)
                return false;
            if (decode(buffer_, frameLength, out)) {
                discardPrefix(frameLength);
                return true;
            }
            // Drop one byte only: a valid HZSC magic may be inside the
            // damaged frame, and the next scan must be able to recover it.
            discardPrefix(1);
        }
    }

    size_t bufferedBytes() const { return buffered_; }

    void reset() { buffered_ = 0; }

  private:
    static const size_t kNoMagic = static_cast<size_t>(-1);
    uint8_t buffer_[MAX_FRAME_SIZE + 3];
    size_t buffered_ = 0;

    size_t findMagic() const
    {
        if (buffered_ < 4)
            return kNoMagic;
        for (size_t i = 0; i + 4 <= buffered_; ++i) {
            if (buffer_[i] == 'H' && buffer_[i + 1] == 'Z' &&
                buffer_[i + 2] == 'S' && buffer_[i + 3] == 'C')
                return i;
        }
        return kNoMagic;
    }

    void discardPrefix(size_t count)
    {
        if (count >= buffered_) {
            buffered_ = 0;
            return;
        }
        memmove(buffer_, buffer_ + count, buffered_ - count);
        buffered_ -= count;
    }

    void keepPossibleMagicPrefix()
    {
        size_t keep = buffered_ < 3 ? buffered_ : 3;
        while (keep) {
            if (buffer_[buffered_ - keep] == 'H' &&
                (keep < 2 || buffer_[buffered_ - keep + 1] == 'Z') &&
                (keep < 3 || buffer_[buffered_ - keep + 2] == 'S'))
                break;
            --keep;
        }
        if (buffered_ > keep)
            discardPrefix(buffered_ - keep);
    }
};

} // namespace HzUsbServiceProtocol
