#include "horizon/HzPeerJournal.h"
#include <string.h>

namespace {
constexpr uint8_t kMagic[4] = {'H', 'Z', 'P', 'J'};
constexpr uint8_t kVersion = 1;
constexpr size_t kLongOffset = 8;
constexpr size_t kShortOffset = kLongOffset + HzSavedPeer::kLongNameBytes;
constexpr size_t kKeyOffset = kShortOffset + HzSavedPeer::kShortNameBytes;
static_assert(kKeyOffset + HzSavedPeer::kPublicKeyBytes == HzPeerJournalCore::kRecordBytes, "bad record size");

void put16(uint8_t *p, uint16_t value)
{
    p[0] = static_cast<uint8_t>(value);
    p[1] = static_cast<uint8_t>(value >> 8);
}
void put32(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i)
        p[i] = static_cast<uint8_t>(value >> (i * 8));
}
void put64(uint8_t *p, uint64_t value)
{
    for (unsigned i = 0; i < 8; ++i)
        p[i] = static_cast<uint8_t>(value >> (i * 8));
}
uint16_t get16(const uint8_t *p)
{
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
}
uint32_t get32(const uint8_t *p)
{
    uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i)
        value |= static_cast<uint32_t>(p[i]) << (i * 8);
    return value;
}
uint64_t get64(const uint8_t *p)
{
    uint64_t value = 0;
    for (unsigned i = 0; i < 8; ++i)
        value |= static_cast<uint64_t>(p[i]) << (i * 8);
    return value;
}

// CRC-32/ISO-HDLC, только детектор случайного повреждения, не MAC.
uint32_t checksum(const uint8_t *bytes, size_t size)
{
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < size; ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
    }
    return crc ^ UINT32_MAX;
}

bool zeros(const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; ++i)
        if (p[i] != 0)
            return false;
    return true;
}
bool validId(uint32_t id) { return id != 0 && id != UINT32_MAX; }

bool validText(const HzStringView &text, size_t limit)
{
    return text.size <= limit && (text.data || text.size == 0) &&
           (text.size == 0 || memchr(text.data, '\0', text.size) == nullptr);
}
bool validBytes(const HzBytesView &bytes)
{
    return (bytes.size == 0 || bytes.size == HzSavedPeer::kPublicKeyBytes) && (bytes.data || bytes.size == 0);
}
size_t nameLength(const char *name, size_t max)
{
    size_t n = 0;
    while (n < max && name[n])
        ++n;
    return n;
}

void encodeRecord(uint8_t *out, const HzSavedPeer &peer)
{
    memset(out, 0, HzPeerJournalCore::kRecordBytes);
    put32(out, peer.id);
    const size_t longLen = nameLength(peer.longName, HzSavedPeer::kLongNameBytes);
    const size_t shortLen = nameLength(peer.shortName, HzSavedPeer::kShortNameBytes);
    out[4] = static_cast<uint8_t>(longLen);
    out[5] = static_cast<uint8_t>(shortLen);
    out[6] = peer.advertisedKeySize;
    memcpy(out + kLongOffset, peer.longName, longLen);
    memcpy(out + kShortOffset, peer.shortName, shortLen);
    if (peer.advertisedKeySize)
        memcpy(out + kKeyOffset, peer.advertisedKey, HzSavedPeer::kPublicKeyBytes);
}
void decodeRecord(HzSavedPeer &peer, const uint8_t *in)
{
    peer = HzSavedPeer{};
    peer.id = get32(in);
    memcpy(peer.longName, in + kLongOffset, in[4]);
    memcpy(peer.shortName, in + kShortOffset, in[5]);
    peer.advertisedKeySize = in[6];
    if (peer.advertisedKeySize)
        memcpy(peer.advertisedKey, in + kKeyOffset, HzSavedPeer::kPublicKeyBytes);
}
bool samePeer(const HzSavedPeer &a, const HzSavedPeer &b)
{
    return a.id == b.id && a.advertisedKeySize == b.advertisedKeySize &&
           memcmp(a.longName, b.longName, sizeof(a.longName)) == 0 &&
           memcmp(a.shortName, b.shortName, sizeof(a.shortName)) == 0 &&
           memcmp(a.advertisedKey, b.advertisedKey, sizeof(a.advertisedKey)) == 0;
}
bool sameEncodedRecord(const uint8_t *record, const HzSavedPeer &peer)
{
    uint8_t expected[HzPeerJournalCore::kRecordBytes];
    encodeRecord(expected, peer);
    return memcmp(record, expected, sizeof(expected)) == 0;
}
} // namespace

HzPeerJournalCore::HzPeerJournalCore(IHzPeerSlots &slots, HzSavedPeer *peers, size_t capacity, uint8_t *scratch,
                                     size_t scratchSize)
    : slots_(slots), peers_(peers), capacity_(capacity), scratch_(scratch), scratchSize_(scratchSize),
      configured_(capacity <= kMaximumCapacity && (capacity == 0 || peers != nullptr) && scratch != nullptr &&
                  scratchSize >= kHeaderBytes + capacity * kRecordBytes + kTrailerBytes)
{
}

HzPeerJournalCore::State HzPeerJournalCore::fail(State state)
{
    // Нельзя предоставлять предыдущее RAM-состояние как актуальное после
    // неполного открытия либо неопределённой записи.
    for (size_t i = 0; i < count_; ++i)
        peers_[i] = HzSavedPeer{};
    count_ = 0;
    generation_ = 0;
    active_ = 0;
    state_ = state;
    return state_;
}

HzPeerJournalCore::Probe HzPeerJournalCore::readSlot(uint8_t slot, Meta &meta)
{
    meta = Meta{};
    size_t used = 0;
    const IHzPeerSlots::Read result = slots_.read(slot, scratch_, scratchSize_, used);
    if (result == IHzPeerSlots::Read::Missing)
        return Probe::Missing;
    if (result == IHzPeerSlots::Read::TooLarge)
        return Probe::TooLarge;
    if (result != IHzPeerSlots::Read::Found)
        return Probe::IoError;
    if (used > scratchSize_)
        return Probe::TooLarge;
    if (used < kHeaderBytes + kTrailerBytes || memcmp(scratch_, kMagic, sizeof(kMagic)) != 0)
        return Probe::Corrupt;
    if (scratch_[4] != kVersion)
        return Probe::Unsupported; // неизвестную версию не перезаписываем
    if (scratch_[5] != 0)
        return Probe::Corrupt;
    const uint16_t count = get16(scratch_ + 6);
    const uint64_t generation = get64(scratch_ + 8);
    if (count > capacity_)
        return Probe::TooLarge;
    const size_t expected = kHeaderBytes + static_cast<size_t>(count) * kRecordBytes + kTrailerBytes;
    if (used != expected || generation == 0 || get32(scratch_ + used - kTrailerBytes) != checksum(scratch_, used - kTrailerBytes))
        return Probe::Corrupt;

    for (size_t i = 0; i < count; ++i) {
        const uint8_t *record = scratch_ + kHeaderBytes + i * kRecordBytes;
        const uint32_t id = get32(record);
        const size_t longLen = record[4], shortLen = record[5], keyLen = record[6];
        if (!validId(id) || longLen > HzSavedPeer::kLongNameBytes || shortLen > HzSavedPeer::kShortNameBytes ||
            (keyLen != 0 && keyLen != HzSavedPeer::kPublicKeyBytes) || record[7] != 0)
            return Probe::Corrupt;
        if ((longLen && memchr(record + kLongOffset, '\0', longLen)) ||
            (shortLen && memchr(record + kShortOffset, '\0', shortLen)) ||
            !zeros(record + kLongOffset + longLen, HzSavedPeer::kLongNameBytes - longLen) ||
            !zeros(record + kShortOffset + shortLen, HzSavedPeer::kShortNameBytes - shortLen) ||
            (keyLen == 0 && !zeros(record + kKeyOffset, HzSavedPeer::kPublicKeyBytes)))
            return Probe::Corrupt;
        for (size_t previous = 0; previous < i; ++previous) {
            if (get32(scratch_ + kHeaderBytes + previous * kRecordBytes) == id)
                return Probe::Corrupt;
        }
    }
    meta.count = count;
    meta.generation = generation;
    return Probe::Found;
}

void HzPeerJournalCore::decodePeers(const Meta &meta)
{
    for (size_t i = 0; i < count_; ++i)
        peers_[i] = HzSavedPeer{};
    count_ = meta.count;
    for (size_t i = 0; i < count_; ++i)
        decodeRecord(peers_[i], scratch_ + kHeaderBytes + i * kRecordBytes);
}

HzPeerJournalCore::State HzPeerJournalCore::open()
{
    fail(State::NotOpened);
    if (!configured_)
        return fail(State::InvalidConfiguration);
    Meta a, b;
    const Probe first = readSlot(0, a);
    switch (first) {
    case Probe::Found: decodePeers(a); break;
    case Probe::Missing: break;
    case Probe::IoError: return fail(State::IoError);
    case Probe::TooLarge: return fail(State::TooLarge);
    case Probe::Corrupt: return fail(State::Corrupt);
    case Probe::Unsupported: return fail(State::Unsupported);
    }
    const Probe second = readSlot(1, b);
    switch (second) {
    case Probe::Found: case Probe::Missing: break;
    case Probe::IoError: return fail(State::IoError);
    case Probe::TooLarge: return fail(State::TooLarge);
    case Probe::Corrupt: return fail(State::Corrupt);
    case Probe::Unsupported: return fail(State::Unsupported);
    }

    if (first == Probe::Missing && second == Probe::Missing)
        return fail(State::Uninitialized);
    if (first == Probe::Missing) // инициализация всегда создаёт слот 0
        return fail(State::Inconsistent);
    if (second == Probe::Missing) {
        if (a.generation != 1)
            return fail(State::Inconsistent); // мог исчезнуть более новый слот
        // Неотличимо от потери уже записанного поколения 2. Это не проверка
        // первичной установки и не гарантия обнаружения удаления/отката.
        active_ = 0;
        generation_ = a.generation;
        return state_ = State::Ready;
    }
    // При обычном последовательном обновлении поколения соседствуют. Нельзя
    // молча принять одинаковые, пропущенные или переполненные поколения.
    if (a.generation < b.generation && b.generation - a.generation == 1) {
        decodePeers(b); // scratch всё ещё содержит слот 1
        active_ = 1;
        generation_ = b.generation;
    } else if (b.generation < a.generation && a.generation - b.generation == 1) {
        active_ = 0; // слот 0 уже декодирован
        generation_ = a.generation;
    } else {
        return fail(State::Inconsistent);
    }
    return state_ = State::Ready;
}

bool HzPeerJournalCore::copyPeer(uint32_t id, HzSavedPeer &out) const
{
    out = HzSavedPeer{};
    if (state_ != State::Ready)
        return false;
    for (size_t i = 0; i < count_; ++i) {
        if (peers_[i].id == id) {
            out = peers_[i];
            return true;
        }
    }
    return false;
}

bool HzPeerJournalCore::copyPeerAt(size_t index, HzSavedPeer &out) const
{
    out = HzSavedPeer{};
    if (state_ != State::Ready || index >= count_)
        return false;
    out = peers_[index];
    return true;
}

bool HzPeerJournalCore::currentMatches(const Meta &meta) const
{
    if (meta.generation != generation_ || meta.count != count_)
        return false;
    for (size_t i = 0; i < count_; ++i) {
        if (!sameEncodedRecord(scratch_ + kHeaderBytes + i * kRecordBytes, peers_[i]))
            return false;
    }
    return true;
}

bool HzPeerJournalCore::proposedMatches(const Meta &meta, Change change, size_t index,
                                        const HzSavedPeer *replacement) const
{
    const size_t expectedCount = count_ + (change == Change::Append ? 1 : 0) - (change == Change::Erase ? 1 : 0);
    if (meta.count != expectedCount)
        return false;
    size_t target = 0;
    for (size_t i = 0; i < count_; ++i) {
        if (change == Change::Erase && i == index)
            continue;
        const HzSavedPeer &peer = change == Change::Update && i == index ? *replacement : peers_[i];
        if (!sameEncodedRecord(scratch_ + kHeaderBytes + target * kRecordBytes, peer))
            return false;
        ++target;
    }
    if (change == Change::Append &&
        !sameEncodedRecord(scratch_ + kHeaderBytes + target * kRecordBytes, *replacement))
        return false;
    return true;
}

bool HzPeerJournalCore::verifyBeforeWrite()
{
    Meta current, previous;
    if (readSlot(active_, current) != Probe::Found || !currentMatches(current))
        return false;
    const Probe other = readSlot(static_cast<uint8_t>(1u - active_), previous);
    if (generation_ == 1)
        return active_ == 0 && other == Probe::Missing;
    return other == Probe::Found && previous.generation == generation_ - 1;
}

HzPeerJournalCore::State HzPeerJournalCore::check()
{
    if (state_ != State::Ready)
        return state_;
    if (!verifyBeforeWrite())
        return fail(State::Uncertain);
    return state_;
}

size_t HzPeerJournalCore::encode(uint64_t generation, Change change, size_t index, const HzSavedPeer *replacement)
{
    const size_t nextCount = count_ + (change == Change::Append ? 1 : 0) - (change == Change::Erase ? 1 : 0);
    const size_t size = kHeaderBytes + nextCount * kRecordBytes + kTrailerBytes;
    memset(scratch_, 0, size);
    memcpy(scratch_, kMagic, sizeof(kMagic));
    scratch_[4] = kVersion;
    put16(scratch_ + 6, static_cast<uint16_t>(nextCount));
    put64(scratch_ + 8, generation);
    size_t target = 0;
    for (size_t i = 0; i < count_; ++i) {
        if (change == Change::Erase && i == index)
            continue;
        const HzSavedPeer &peer = change == Change::Update && i == index ? *replacement : peers_[i];
        encodeRecord(scratch_ + kHeaderBytes + target++ * kRecordBytes, peer);
    }
    if (change == Change::Append)
        encodeRecord(scratch_ + kHeaderBytes + target * kRecordBytes, *replacement);
    put32(scratch_ + size - kTrailerBytes, checksum(scratch_, size - kTrailerBytes));
    return size;
}

HzPeerJournalCore::Result HzPeerJournalCore::initializeNew()
{
    if (state_ != State::Uninitialized)
        return Result::NotReady;
    Meta meta;
    if (readSlot(0, meta) != Probe::Missing || readSlot(1, meta) != Probe::Missing) {
        fail(State::Uncertain);
        return Result::Indeterminate;
    }
    const size_t size = encode(1, Change::None, 0, nullptr);
    if (slots_.replace(0, scratch_, size) != IHzPeerSlots::Write::Durable || readSlot(0, meta) != Probe::Found ||
        meta.generation != 1 || !proposedMatches(meta, Change::None, 0, nullptr) || readSlot(1, meta) != Probe::Missing) {
        fail(State::Uncertain);
        return Result::Indeterminate;
    }
    generation_ = 1;
    active_ = 0;
    state_ = State::Ready;
    return Result::Saved;
}

HzPeerJournalCore::Result HzPeerJournalCore::commit(Change change, size_t index, const HzSavedPeer *replacement)
{
    if (generation_ == UINT64_MAX)
        return Result::GenerationExhausted;
    if (!verifyBeforeWrite()) {
        fail(State::Uncertain);
        return Result::Indeterminate;
    }
    const uint64_t next = generation_ + 1;
    const uint8_t target = static_cast<uint8_t>(1u - active_);
    const size_t size = encode(next, change, index, replacement);
    Meta meta;
    if (slots_.replace(target, scratch_, size) != IHzPeerSlots::Write::Durable || readSlot(target, meta) != Probe::Found ||
        meta.generation != next || !proposedMatches(meta, change, index, replacement) ||
        readSlot(active_, meta) != Probe::Found || !currentMatches(meta)) {
        fail(State::Uncertain);
        return Result::Indeterminate;
    }
    if (change == Change::Append) {
        peers_[count_++] = *replacement;
    } else if (change == Change::Update) {
        peers_[index] = *replacement;
    } else if (change == Change::Erase) {
        for (size_t i = index; i + 1 < count_; ++i)
            peers_[i] = peers_[i + 1];
        peers_[--count_] = HzSavedPeer{};
    }
    generation_ = next;
    active_ = target;
    return Result::Saved;
}

HzPeerJournalCore::Result HzPeerJournalCore::remember(const HzPeerUpdate &update)
{
    if (state_ != State::Ready)
        return Result::NotReady;
    if (!validId(update.id) || !validText(update.longName, HzSavedPeer::kLongNameBytes) ||
        !validText(update.shortName, HzSavedPeer::kShortNameBytes) || !validBytes(update.advertisedKey))
        return Result::Invalid;
    size_t index = 0;
    while (index < count_ && peers_[index].id != update.id)
        ++index;
    if (index == count_ && count_ == capacity_)
        return Result::Full;

    HzSavedPeer next = index < count_ ? peers_[index] : HzSavedPeer{};
    next.id = update.id;
    if (update.longName.size) {
        memset(next.longName, 0, sizeof(next.longName));
        memcpy(next.longName, update.longName.data, update.longName.size);
    }
    if (update.shortName.size) {
        memset(next.shortName, 0, sizeof(next.shortName));
        memcpy(next.shortName, update.shortName.data, update.shortName.size);
    }
    if (update.advertisedKey.size) {
        if (next.advertisedKeySize && memcmp(next.advertisedKey, update.advertisedKey.data, HzSavedPeer::kPublicKeyBytes) != 0)
            return Result::KeyConflict; // не подменяем даже пока непроверенный ключ
        memcpy(next.advertisedKey, update.advertisedKey.data, HzSavedPeer::kPublicKeyBytes);
        next.advertisedKeySize = HzSavedPeer::kPublicKeyBytes;
    }
    if (index < count_ && samePeer(peers_[index], next))
        return Result::Unchanged;
    return commit(index == count_ ? Change::Append : Change::Update, index, &next);
}

HzPeerJournalCore::Result HzPeerJournalCore::eraseExplicit(uint32_t id)
{
    if (state_ != State::Ready)
        return Result::NotReady;
    if (!validId(id))
        return Result::Invalid;
    size_t index = 0;
    while (index < count_ && peers_[index].id != id)
        ++index;
    return index == count_ ? Result::Unchanged : commit(Change::Erase, index, nullptr);
}
