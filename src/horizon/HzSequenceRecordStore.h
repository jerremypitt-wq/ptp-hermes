#pragma once
#include "horizon/HzSequenceLease.h"
#include <array>
#include <stddef.h>

// Experimental storage seam, NOT an ESP/LittleFS implementation. One exclusive
// serialized owner must cover ALL read/replace operations and instances; no
// external writers, clone, rollback or stale reads. read must return the exact
// complete record, no truncated or hidden suffix. Missing/error both fail.
// Durable means atomic replacement persisted through power loss; otherwise
// Indeterminate (old OR new may remain). Never interpret flush alone as proof.
class IHzAtomicSequenceRecord {
  public:
    enum class Write : uint8_t { Durable, Indeterminate };
    virtual ~IHzAtomicSequenceRecord() = default;
    virtual bool read(uint8_t *out, size_t capacity, size_t &used) noexcept = 0;
    virtual Write replace(const uint8_t *bytes, size_t size) noexcept = 0;
};

// A LOCAL record codec, NOT an on-air format or an authorization token.
// Exactly 32 bytes: HZSQ, version=1 + 3 zero bytes, source u32le, session
// u64le, high-water u64le, CRC32/ISO-HDLC u32le of preceding 28 bytes.
// CRC is accidental error detection only; forging/rollback is trivial.
struct HzSequenceRecord {
    static constexpr size_t kSize = 32;
    using Bytes = std::array<uint8_t, kSize>;
    static uint32_t crc(const uint8_t *p, size_t n)
    {
        uint32_t c = UINT32_MAX;
        for (size_t i = 0; i < n; ++i) {
            c ^= p[i];
            for (unsigned b = 0; b < 8; ++b)
                c = (c >> 1) ^ ((c & 1) ? 0xedb88320u : 0u);
        }
        return ~c;
    }
    static void put(uint8_t *p, uint64_t v, size_t n)
    { for (size_t i = 0; i < n; ++i) { p[i] = uint8_t(v); v >>= 8; } }
    static uint64_t get(const uint8_t *p, size_t n)
    { uint64_t v = 0; for (size_t i = 0; i < n; ++i) v |= uint64_t(p[i]) << (8*i); return v; }
    // Encoding does NOT authorize initial state. No store initialization API
    // exists; secure provisioning must create a binding independently.
    static bool encode(uint32_t source, uint64_t session, uint64_t high, Bytes &out)
    {
        out = Bytes{};
        if (!source || source == UINT32_MAX || !session) return false;
        out[0]='H'; out[1]='Z'; out[2]='S'; out[3]='Q'; out[4]=1;
        put(out.data()+8, source, 4); put(out.data()+12, session, 8);
        put(out.data()+20, high, 8); put(out.data()+28, crc(out.data(), 28), 4);
        return true;
    }
    static bool decode(const Bytes &in, uint32_t source, uint64_t session, uint64_t &high)
    {
        high = 0;
        if (!source || source == UINT32_MAX || !session ||
            in[0]!='H' || in[1]!='Z' || in[2]!='S' || in[3]!='Q' || in[4]!=1 ||
            in[5] || in[6] || in[7] || get(in.data()+8, 4)!=source ||
            get(in.data()+12, 8)!=session || get(in.data()+28, 4)!=crc(in.data(),28)) return false;
        high = get(in.data()+20, 8);
        return true;
    }
};

// Experimental single-binding lease backend over the above strong contract.
// NO production atomic-record backend or anti-rollback mechanism exists.
// Cannot by itself meet the lease store's anti-rollback/clone requirements.
// No auto-create, repair, fallback to an older record, reset or migration.
// Any uncertain I/O/record error latches a fault for this instance. An ordinary
// expected-value conflict does not fault, and never writes. Before rebuilding
// after fault, confirm backend health and fence all old callers.
class HzSequenceRecordStore final : public IHzSequenceLeaseStore {
  public:
    explicit HzSequenceRecordStore(IHzAtomicSequenceRecord &record) : record_(record) {}
    HzSequenceRecordStore(const HzSequenceRecordStore &) = delete;
    HzSequenceRecordStore &operator=(const HzSequenceRecordStore &) = delete;
    HzSequenceRecordStore(HzSequenceRecordStore &&) = delete;
    HzSequenceRecordStore &operator=(HzSequenceRecordStore &&) = delete;
    bool readHighWater(uint32_t source, uint64_t session, uint64_t &value) noexcept override
    {
        value = 0;
        if (fault_) return false;
        HzSequenceRecord::Bytes bytes{};
        size_t used = 0;
        if (!record_.read(bytes.data(), bytes.size(), used) || used != bytes.size() ||
            !HzSequenceRecord::decode(bytes, source, session, value)) {
            fault_ = true;
            return false;
        }
        return true;
    }
    Advance advance(uint32_t source, uint64_t session, uint64_t expected, uint64_t desired) noexcept override
    {
        if (fault_ || desired <= expected) return Advance::Error;
        uint64_t high = 0;
        if (!readHighWater(source, session, high)) return Advance::Error;
        if (high != expected) return Advance::Conflict;
        HzSequenceRecord::Bytes bytes{};
        if (!HzSequenceRecord::encode(source, session, desired, bytes)) return Advance::Error;
        if (record_.replace(bytes.data(), bytes.size()) != IHzAtomicSequenceRecord::Write::Durable) {
            fault_ = true;
            return Advance::Error;
        }
        // Successful readback is an additional consistency check, NOT proof
        // of durability. The storage contract must still supply that proof.
        uint64_t checked = 0;
        if (!readHighWater(source, session, checked) || checked != desired) {
            fault_ = true;
            return Advance::Error;
        }
        return Advance::Committed;
    }
    bool faulted() const { return fault_; }
  private:
    IHzAtomicSequenceRecord &record_;
    bool fault_ = false;
};
