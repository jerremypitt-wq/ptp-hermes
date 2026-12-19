#include "horizon/HzSequenceRecordStore.h"
#include <cassert>
#include <cstring>
using Record = HzSequenceRecord;
using A = IHzSequenceLeaseStore::Advance;
struct Disk : IHzAtomicSequenceRecord {
    Record::Bytes bytes{};
    bool readable = true, lieDurable = false, failReadback = false;
    size_t used = 32, cut = 33;
    unsigned writes = 0;
    bool read(uint8_t *out, size_t capacity, size_t &size) noexcept override {
        assert(capacity == 32);
        size = used;
        if (!readable) return false;
        memcpy(out, bytes.data(), bytes.size()); return true;
    }
    Write replace(const uint8_t *in, size_t n) noexcept override {
        assert(n == 32); ++writes;
        if (!lieDurable) memcpy(bytes.data(), in, cut < n ? cut : n);
        if (failReadback) readable = false;
        return cut <= n ? Write::Indeterminate : Write::Durable;
    }
};
static Disk initial(uint64_t high = 0) {
    Disk disk;
    assert(Record::encode(42, 99, high, disk.bytes));
    return disk;
}
int main() {
    const uint8_t vector[] = "123456789";
    assert(Record::crc(vector, 9) == 0xcbf43926);
    Record::Bytes bytes;
    assert(Record::encode(42, 99, UINT64_MAX, bytes));
    assert(bytes[8] == 42 && bytes[12] == 99 && bytes[20] == 255);
    uint64_t high = 123;
    assert(Record::decode(bytes, 42, 99, high) && high == UINT64_MAX);
    // Every single bit flip rejected (all bytes, including CRC and metadata).
    for (size_t i = 0; i < 32; ++i) for (unsigned bit = 0; bit < 8; ++bit) {
        auto corrupt = bytes; corrupt[i] ^= uint8_t(1u << bit);
        high = 123; assert(!Record::decode(corrupt, 42, 99, high) && high == 0);
    }
    auto unsupported = bytes;
    unsupported[4] = 2;
    Record::put(unsupported.data()+28, Record::crc(unsupported.data(), 28), 4);
    assert(!Record::decode(unsupported, 42, 99, high));
    assert(!Record::decode(bytes, 43, 99, high));
    assert(!Record::decode(bytes, 42, 100, high));
    for (size_t bad : {size_t{0}, size_t{31}, size_t{33}, SIZE_MAX}) {
        auto disk = initial(); disk.used = bad;
        HzSequenceRecordStore store(disk);
        assert(!store.readHighWater(42, 99, high) && !high && store.faulted());
        assert(disk.writes == 0);
    }
    // Torn write injection is STRONGER than the atomic seam allows. On reopen
    // accept only a valid old/new record, otherwise fail without repair.
    for (size_t cut = 0; cut <= 32; ++cut) {
        auto disk = initial(0x1234);
        HzSequenceRecordStore store(disk);
        disk.cut = cut;
        assert(store.advance(42, 99, 0x1234, 0x2345) == A::Error);
        assert(store.faulted());
        assert(store.advance(42, 99, 0x1234, 0x2345) == A::Error);
        HzSequenceRecordStore reopen(disk);
        if (reopen.readHighWater(42, 99, high)) assert(high == 0x1234 || high == 0x2345);
        const unsigned writes = disk.writes;
        assert(writes == 1); // no automatic retry/fallback/repair
    }
    auto disk = initial();
    HzSequenceRecordStore store(disk);
    HzSequenceLease allocator(store);
    assert(allocator.begin(42, 99, 8) == HzSequenceLease::Start::Ready);
    uint64_t number = 123;
    assert(allocator.next(number) == HzSequenceLease::Next::Issued && number == 1);
    HzSequenceRecordStore rebootStore(disk);
    HzSequenceLease reboot(rebootStore);
    assert(reboot.begin(42, 99, 8) == HzSequenceLease::Start::Ready);
    assert(reboot.next(number) == HzSequenceLease::Next::Issued && number == 9);
    const unsigned writes = disk.writes;
    assert(store.advance(42, 99, 8, 16) == A::Conflict);
    assert(store.advance(42, 99, 16, 16) == A::Error);
    assert(disk.writes == writes);
    for (bool readFail : {false, true}) {
        auto broken = initial();
        broken.lieDurable = !readFail;
        broken.failReadback = readFail;
        HzSequenceRecordStore checked(broken);
        assert(checked.advance(42, 99, 0, 8) == A::Error);
        assert(checked.faulted());
    }
    // No initialization of a missing record and no silent reset of corruption.
    Disk missing; missing.readable = false;
    HzSequenceRecordStore absent(missing);
    assert(!absent.readHighWater(42, 99, high) && missing.writes == 0);
}
