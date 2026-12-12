#include "horizon/HzPeerJournal.h"
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using State = HzPeerJournalCore::State;
using Result = HzPeerJournalCore::Result;

// Контрактный двойник; реальные LittleFS, flash и потеря питания не запускаются.
struct MemorySlots final : IHzPeerSlots {
    enum class Fault { None, Before, After, Partial, BadReadback, DamageOther, ReadErrorAfter };
    std::array<std::vector<uint8_t>, 2> bank;
    std::array<bool, 2> present{};
    std::array<bool, 2> readError{};
    Fault fault = Fault::None;
    unsigned writes = 0;
    unsigned reads = 0;

    Read read(uint8_t slot, uint8_t *buffer, size_t capacity, size_t &used) override
    {
        assert(slot < 2);
        ++reads;
        used = 0;
        if (readError[slot]) return Read::Error;
        if (!present[slot]) return Read::Missing;
        if (bank[slot].size() > capacity) return Read::TooLarge;
        used = bank[slot].size();
        if (used) memcpy(buffer, bank[slot].data(), used);
        return Read::Found;
    }
    Write replace(uint8_t slot, const uint8_t *bytes, size_t size) override
    {
        assert(slot < 2);
        ++writes;
        const Fault f = fault;
        fault = Fault::None;
        if (f == Fault::Before) return Write::Indeterminate;
        bank[slot].assign(bytes, bytes + size);
        present[slot] = true;
        if (f == Fault::After) return Write::Indeterminate;
        if (f == Fault::Partial) {
            bank[slot].resize(size / 2); // намеренно нарушенный атомарный контракт
            return Write::Indeterminate;
        }
        if (f == Fault::BadReadback) bank[slot].back() ^= 0x40;
        if (f == Fault::DamageOther) {
            assert(present[1u - slot]);
            bank[1u - slot].back() ^= 0x01; // бэкенд нарушил независимость слотов
        }
        if (f == Fault::ReadErrorAfter) readError[slot] = true;
        return Write::Durable;
    }
};

HzPeerUpdate update(uint32_t id, const char *name = nullptr, const char *shortName = nullptr,
                    const uint8_t *key = nullptr, size_t keySize = 0)
{
    HzPeerUpdate u;
    u.id = id;
    u.longName = {name, name ? strlen(name) : 0};
    u.shortName = {shortName, shortName ? strlen(shortName) : 0};
    u.advertisedKey = {key, keySize};
    return u;
}
std::array<uint8_t, 32> keyFor(uint32_t id, uint8_t salt = 0)
{
    std::array<uint8_t, 32> result{};
    for (size_t i = 0; i < result.size(); ++i)
        result[i] = static_cast<uint8_t>(id * 17u + i * 3u + salt);
    return result;
}
uint32_t crc32(const uint8_t *bytes, size_t size)
{
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < size; ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
    }
    return crc ^ UINT32_MAX;
}
void put32(std::vector<uint8_t> &bytes, size_t offset, uint32_t value)
{
    assert(offset + 4 <= bytes.size());
    for (unsigned i = 0; i < 4; ++i) bytes[offset + i] = static_cast<uint8_t>(value >> (i * 8));
}
void put64(std::vector<uint8_t> &bytes, size_t offset, uint64_t value)
{
    assert(offset + 8 <= bytes.size());
    for (unsigned i = 0; i < 8; ++i) bytes[offset + i] = static_cast<uint8_t>(value >> (i * 8));
}
void repairCrc(std::vector<uint8_t> &bytes)
{
    assert(bytes.size() >= 4);
    put32(bytes, bytes.size() - 4, crc32(bytes.data(), bytes.size() - 4));
}
uint64_t generation(const std::vector<uint8_t> &bytes)
{
    assert(bytes.size() >= 16);
    uint64_t result = 0;
    for (unsigned i = 0; i < 8; ++i) result |= static_cast<uint64_t>(bytes[8 + i]) << (i * 8);
    return result;
}
size_t newest(const MemorySlots &s)
{
    assert(s.present[0] && s.present[1]);
    return generation(s.bank[0]) > generation(s.bank[1]) ? 0 : 1;
}

template <size_t N> void initialize(HzPeerJournal<N> &journal)
{
    assert(journal.open() == State::Uninitialized);
    assert(journal.initializeNew() == Result::Saved);
    assert(journal.state() == State::Ready && journal.count() == 0 && journal.generation() == 1);
}

void basicAndCapacity()
{
    MemorySlots storage;
    HzPeerJournal<25> journal(storage);
    HzSavedPeer out;
    assert(journal.state() == State::NotOpened);
    assert(journal.remember(update(1)) == Result::NotReady);
    assert(!journal.copyPeer(1, out));
    initialize(journal);
    // Golden snapshot: magic, version, zero entries, generation 1, CRC-32.
    const std::array<uint8_t, 20> empty = {
        0x48, 0x5a, 0x50, 0x4a, 0x01, 0x00, 0x00, 0x00,
        0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x25, 0xcb, 0x96, 0xaf // Python zlib.crc32 of the preceding 16 bytes
    };
    assert(storage.bank[0].size() == empty.size());
    assert(memcmp(storage.bank[0].data(), empty.data(), empty.size()) == 0);
    assert(crc32(storage.bank[0].data(), empty.size() - 4) ==
           (static_cast<uint32_t>(storage.bank[0][16]) | static_cast<uint32_t>(storage.bank[0][17]) << 8 |
            static_cast<uint32_t>(storage.bank[0][18]) << 16 | static_cast<uint32_t>(storage.bank[0][19]) << 24));
    assert(journal.initializeNew() == Result::NotReady);
    const auto firstKey = keyFor(1);
    assert(journal.remember(update(1, "Alice", "AL", firstKey.data(), firstKey.size())) == Result::Saved);
    assert(journal.copyPeer(1, out) && out.id == 1 && std::string(out.longName) == "Alice");
    assert(out.advertisedKeySize == 32 && memcmp(out.advertisedKey, firstKey.data(), 32) == 0);
    const unsigned savedWrites = storage.writes;
    assert(journal.remember(update(1)) == Result::Unchanged);
    assert(journal.remember(update(1, out.longName, out.shortName, out.advertisedKey, out.advertisedKeySize)) == Result::Unchanged);
    auto otherKey = keyFor(1, 1);
    assert(journal.remember(update(1, "An impostor", nullptr, otherKey.data(), otherKey.size())) == Result::KeyConflict);
    assert(storage.writes == savedWrites);
    assert(journal.copyPeer(1, out) && std::string(out.longName) == "Alice");
    assert(journal.remember(update(1, "Alicia")) == Result::Saved);
    assert(journal.copyPeer(1, out) && std::string(out.longName) == "Alicia");
    assert(out.advertisedKeySize == 32 && memcmp(out.advertisedKey, firstKey.data(), 32) == 0);

    // 25 записей, в том числе условно закрытые лички: никакого LRU/вытеснения.
    for (uint32_t id = 2; id <= 25; ++id) {
        auto key = keyFor(id);
        assert(journal.remember(update(id, "Closed peer", nullptr, key.data(), key.size())) == Result::Saved);
    }
    assert(journal.count() == 25);
    const unsigned beforeFull = storage.writes;
    assert(journal.remember(update(26, "New")) == Result::Full);
    assert(storage.writes == beforeFull && journal.count() == 25);
    for (uint32_t id = 1; id <= 25; ++id) assert(journal.copyPeer(id, out));
    assert(journal.remember(update(25, "Updated at full")) == Result::Saved);
    HzPeerJournal<25> restarted(storage);
    assert(restarted.open() == State::Ready && restarted.count() == 25);
    for (uint32_t id = 1; id <= 25; ++id) {
        assert(restarted.copyPeer(id, out));
        const auto key = keyFor(id);
        assert(out.advertisedKeySize == 32 && memcmp(out.advertisedKey, key.data(), 32) == 0);
    }
    assert(restarted.eraseExplicit(7) == Result::Saved);
    assert(!restarted.copyPeer(7, out));
    assert(restarted.remember(update(26, "New")) == Result::Saved);
    assert(restarted.count() == 25 && restarted.copyPeer(26, out));
    std::array<bool, 27> seen{};
    for (size_t index = 0; index < restarted.count(); ++index) {
        assert(restarted.copyPeerAt(index, out) && out.id > 0 && out.id <= 26 && !seen[out.id]);
        seen[out.id] = true;
    }
    assert(!seen[7] && seen[26]);
    assert(!restarted.copyPeerAt(restarted.count(), out) && out.id == 0);
    assert(restarted.eraseExplicit(7) == Result::Unchanged);
    HzPeerJournal<25> again(storage);
    assert(again.open() == State::Ready && again.count() == 25);
    assert(!again.copyPeer(7, out) && again.copyPeer(26, out));
    for (uint32_t id = 1; id <= 25; ++id) if (id != 7) assert(again.copyPeer(id, out));
}

void maximumCapacity()
{
    MemorySlots storage;
    HzPeerJournal<250> journal(storage);
    initialize(journal);
    for (uint32_t id = 1; id <= 250; ++id) {
        auto key = keyFor(id);
        assert(journal.remember(update(id, "closed", nullptr, key.data(), key.size())) == Result::Saved);
    }
    assert(journal.count() == 250);
    const unsigned writes = storage.writes;
    assert(journal.remember(update(251, "new")) == Result::Full);
    assert(storage.writes == writes);
    HzPeerJournal<250> reopened(storage);
    assert(reopened.open() == State::Ready && reopened.count() == 250);
    for (uint32_t id = 1; id <= 250; ++id) {
        HzSavedPeer peer;
        const auto key = keyFor(id);
        assert(reopened.copyPeer(id, peer));
        assert(peer.advertisedKeySize == 32 && memcmp(peer.advertisedKey, key.data(), 32) == 0);
    }
    printf("250-entry journal object: %zu bytes on this host\n", sizeof(journal));
}

void invalidInputsAndZeroCapacity()
{
    // Защита и для будущего наследника, который ошибочно передал плохие буферы.
    struct Custom final : HzPeerJournalCore {
        Custom(IHzPeerSlots &s, HzSavedPeer *p, size_t n, uint8_t *b, size_t bytes)
            : HzPeerJournalCore(s, p, n, b, bytes) {}
    };
    MemorySlots invalidStorage;
    HzSavedPeer one[1];
    uint8_t scratch[20]{};
    Custom noPeers(invalidStorage, nullptr, 1, scratch, sizeof(scratch));
    assert(noPeers.open() == State::InvalidConfiguration);
    Custom tooSmall(invalidStorage, one, 1, scratch, sizeof(scratch));
    assert(tooSmall.open() == State::InvalidConfiguration);
    Custom overflow(invalidStorage, one, SIZE_MAX, scratch, sizeof(scratch));
    assert(overflow.open() == State::InvalidConfiguration);
    assert(invalidStorage.reads == 0 && invalidStorage.writes == 0);

    MemorySlots storage;
    HzPeerJournal<1> journal(storage);
    initialize(journal);
    auto bad = update(0);
    assert(journal.remember(bad) == Result::Invalid);
    bad.id = UINT32_MAX;
    assert(journal.remember(bad) == Result::Invalid);
    bad.id = 1;
    bad.longName = {nullptr, 1};
    assert(journal.remember(bad) == Result::Invalid);
    const char withNull[] = {'A', '\0', 'B'};
    bad.longName = {withNull, sizeof(withNull)};
    assert(journal.remember(bad) == Result::Invalid);
    const std::array<char, 40> tooLong{};
    bad.longName = {tooLong.data(), tooLong.size()};
    assert(journal.remember(bad) == Result::Invalid);
    bad = update(1);
    bad.shortName = {"12345", 5};
    assert(journal.remember(bad) == Result::Invalid);
    bad = update(1);
    bad.advertisedKey = {nullptr, 32};
    assert(journal.remember(bad) == Result::Invalid);
    auto key = keyFor(1);
    bad.advertisedKey = {key.data(), 31};
    assert(journal.remember(bad) == Result::Invalid);
    assert(journal.eraseExplicit(0) == Result::Invalid);
    assert(storage.writes == 1 && journal.count() == 0);
    assert(journal.remember(update(1, "valid", "ok", key.data(), key.size())) == Result::Saved);
    assert(journal.remember(update(2, "valid")) == Result::Full);

    MemorySlots zeroStorage;
    HzPeerJournal<0> zero(zeroStorage);
    initialize(zero);
    assert(zero.capacity() == 0 && zero.remember(update(1)) == Result::Full);
    assert(zero.eraseExplicit(1) == Result::Unchanged);
    HzPeerJournal<0> reread(zeroStorage);
    assert(reread.open() == State::Ready && reread.count() == 0);
}

void uncertainWrites()
{
    for (auto mode : {MemorySlots::Fault::Before, MemorySlots::Fault::After, MemorySlots::Fault::Partial,
                      MemorySlots::Fault::BadReadback, MemorySlots::Fault::DamageOther, MemorySlots::Fault::ReadErrorAfter}) {
        MemorySlots storage;
        HzPeerJournal<3> journal(storage);
        initialize(journal);
        const std::vector<uint8_t> old = storage.bank[0];
        storage.fault = mode;
        assert(journal.remember(update(11, "peer")) == Result::Indeterminate);
        assert(journal.state() == State::Uncertain && journal.count() == 0);
        const unsigned writes = storage.writes;
        assert(journal.remember(update(12)) == Result::NotReady);
        assert(journal.eraseExplicit(11) == Result::NotReady);
        assert(storage.writes == writes);
        storage.readError = {};
        const State reopened = journal.open();
        HzSavedPeer out;
        if (mode == MemorySlots::Fault::Before) {
            assert(reopened == State::Ready && journal.generation() == 1 && !journal.copyPeer(11, out));
            assert(storage.bank[0] == old);
        } else if (mode == MemorySlots::Fault::After || mode == MemorySlots::Fault::ReadErrorAfter) {
            assert(reopened == State::Ready && journal.generation() == 2 && journal.copyPeer(11, out));
            assert(journal.remember(update(11, "peer")) == Result::Unchanged);
            assert(storage.bank[0] == old);
        } else {
            assert(reopened == State::Corrupt);
            assert(journal.initializeNew() == Result::NotReady);
            assert(journal.remember(update(13)) == Result::NotReady);
            assert(storage.writes == writes);
            if (mode != MemorySlots::Fault::DamageOther) assert(storage.bank[0] == old);
        }
    }
    // Первая запись также может завершиться неопределённо; не переписывать вслепую.
    MemorySlots storage;
    HzPeerJournal<1> j(storage);
    assert(j.open() == State::Uninitialized);
    storage.fault = MemorySlots::Fault::After;
    assert(j.initializeNew() == Result::Indeterminate);
    assert(j.state() == State::Uncertain);
    assert(j.open() == State::Ready && j.generation() == 1 && j.count() == 0);
}

// Предел обнаружения потери, а не гарантия защиты: после исчезновения файлов
// один и тот же наблюдаемый набор байтов может иметь разные истории. Удаление
// вне бэкенда моделирует нарушение нормальных условий и будущую порчу ФС.
void missingSlotAmbiguity()
{
    MemorySlots fresh;
    HzPeerJournal<3> firstBoot(fresh);
    initialize(firstBoot);
    assert(fresh.present[0] && !fresh.present[1]);
    const auto initialBytes = fresh.bank[0];
    const unsigned initialWrites = fresh.writes;
    HzPeerJournal<3> cleanReboot(fresh);
    assert(cleanReboot.open() == State::Ready && cleanReboot.generation() == 1);
    assert(cleanReboot.check() == State::Ready && cleanReboot.count() == 0);
    assert(fresh.writes == initialWrites);

    // После успешного поколения 2 потеря слота 1 неотличима от cleanReboot.
    auto lostLatest = fresh;
    HzPeerJournal<3> live(lostLatest);
    assert(live.open() == State::Ready);
    assert(live.remember(update(7, "closed conversation")) == Result::Saved);
    assert(live.generation() == 2 && generation(lostLatest.bank[1]) == 2);
    assert(lostLatest.bank[0] == initialBytes);
    const unsigned writesBeforeLoss = lostLatest.writes;
    lostLatest.present[1] = false;
    lostLatest.bank[1].clear();
    // До перезапуска RAM ещё знает, что должен существовать слот поколения 2.
    assert(live.check() == State::Uncertain);
    assert(live.remember(update(8)) == Result::NotReady);
    assert(lostLatest.writes == writesBeforeLoss);
    // Новый объект видит в точности то же, что после свежей инициализации.
    assert(lostLatest.present == fresh.present && lostLatest.bank == fresh.bank);
    HzPeerJournal<3> lostReboot(lostLatest);
    HzSavedPeer out;
    assert(lostReboot.open() == State::Ready && lostReboot.generation() == 1);
    assert(lostReboot.check() == State::Ready && lostReboot.count() == 0);
    assert(!lostReboot.copyPeer(7, out));
    assert(lostLatest.writes == writesBeforeLoss);
    // Это известная опасность, а не желаемое свойство будущей базы: дальнейшая
    // запись допустима и не восстанавливает потерянного собеседника.
    assert(lostReboot.remember(update(8, "new")) == Result::Saved);
    assert(lostReboot.copyPeer(8, out) && !lostReboot.copyPeer(7, out));

    // Напротив, отсутствие слота 0 при поколении 2 и отсутствие любого из
    // слотов при поколении 3 не принимаются как готовое состояние.
    MemorySlots twoSlots;
    HzPeerJournal<3> versions(twoSlots);
    initialize(versions);
    assert(versions.remember(update(1)) == Result::Saved);
    {
        auto lostOld = twoSlots;
        lostOld.present[0] = false;
        HzPeerJournal<3> probe(lostOld);
        assert(probe.open() == State::Inconsistent);
    }
    assert(versions.remember(update(2)) == Result::Saved);
    for (size_t missing = 0; missing < 2; ++missing) {
        auto lostOne = twoSlots;
        lostOne.present[missing] = false;
        HzPeerJournal<3> probe(lostOne);
        assert(probe.open() == State::Inconsistent);
    }

    // Отсутствие обоих слотов одинаково для пустого носителя и потери базы.
    MemorySlots neverInitialized;
    auto lostBoth = twoSlots;
    lostBoth.present = {};
    lostBoth.bank = {};
    const unsigned writesBeforeBothLost = lostBoth.writes;
    HzPeerJournal<3> brandNew(neverInitialized);
    HzPeerJournal<3> missingHistory(lostBoth);
    assert(brandNew.open() == State::Uninitialized);
    assert(missingHistory.open() == State::Uninitialized);
    assert(missingHistory.remember(update(3)) == Result::NotReady);
    assert(lostBoth.writes == writesBeforeBothLost && neverInitialized.writes == 0);
    // Метод не получает доказательства происхождения и не проверяет UI.
    // Его явный вызов в таком состоянии создаст пустую базу поверх потери.
    assert(missingHistory.initializeNew() == Result::Saved);
    assert(missingHistory.generation() == 1 && missingHistory.count() == 0);
    assert(!missingHistory.copyPeer(1, out) && !missingHistory.copyPeer(2, out));
}

void failuresAndFormat()
{
    MemorySlots initial;
    HzPeerJournal<3> journal(initial);
    initialize(journal);
    assert(journal.remember(update(1, "first")) == Result::Saved);
    assert(journal.remember(update(2, "second")) == Result::Saved);
    const size_t latest = newest(initial);
    const unsigned baseWrites = initial.writes;
    auto expect = [&](MemorySlots storage, State expected) {
        HzPeerJournal<3> check(storage);
        assert(check.open() == expected);
        assert(check.count() == 0);
        assert(check.initializeNew() == Result::NotReady);
        assert(check.remember(update(3)) == Result::NotReady);
        assert(storage.writes == baseWrites);
    };
    {
        auto storage = initial;
        storage.readError[0] = true;
        expect(storage, State::IoError);
    }
    {
        auto storage = initial;
        storage.present[latest] = false; // прежний слот не доказывает актуальность
        expect(storage, State::Inconsistent);
    }
    {
        auto storage = initial;
        storage.bank[latest].back() ^= 1;
        expect(storage, State::Corrupt);
    }
    {
        auto storage = initial;
        storage.bank[latest].resize(10);
        expect(storage, State::Corrupt);
    }
    {
        auto storage = initial;
        storage.bank[latest][4] = 99;
        repairCrc(storage.bank[latest]);
        expect(storage, State::Unsupported);
    }
    {
        auto storage = initial;
        storage.bank[latest][5] = 1;
        repairCrc(storage.bank[latest]);
        expect(storage, State::Corrupt);
    }
    {
        auto storage = initial;
        put64(storage.bank[latest], 8, generation(storage.bank[1u - latest]));
        repairCrc(storage.bank[latest]);
        expect(storage, State::Inconsistent);
    }
    {
        auto storage = initial;
        put64(storage.bank[latest], 8, 999);
        repairCrc(storage.bank[latest]);
        expect(storage, State::Inconsistent);
    }
    {
        auto storage = initial;
        // Скопировать ID первой записи во вторую, но оставить корректный CRC.
        auto &bytes = storage.bank[latest];
        const size_t first = HzPeerJournalCore::kHeaderBytes;
        const size_t second = first + HzPeerJournalCore::kRecordBytes;
        memcpy(bytes.data() + second, bytes.data() + first, 4);
        repairCrc(bytes);
        expect(storage, State::Corrupt);
    }
    for (size_t offset : {size_t(4), size_t(5), size_t(6), size_t(7), size_t(8)}) {
        auto storage = initial;
        auto &bytes = storage.bank[latest];
        const size_t record = HzPeerJournalCore::kHeaderBytes;
        if (offset == 4) bytes[record + offset] = 40; // name too long
        if (offset == 5) bytes[record + offset] = 5;  // short name too long
        if (offset == 6) bytes[record + offset] = 31; // unsupported key size
        if (offset == 7) bytes[record + offset] = 1;  // reserved
        if (offset == 8) bytes[record + offset] = 0;  // NUL inside name
        repairCrc(bytes);
        expect(storage, State::Corrupt);
    }
    {
        auto storage = initial;
        // Ненулевой хвост вне длины имени не является канонической записью.
        auto &bytes = storage.bank[latest];
        bytes[HzPeerJournalCore::kHeaderBytes + 8 + 10] = 0x41;
        repairCrc(bytes);
        expect(storage, State::Corrupt);
    }
    {
        // Уменьшение сконфигурированной ёмкости не должно усекать старые данные.
        auto storage = initial;
        HzPeerJournal<1> small(storage);
        assert(small.open() == State::TooLarge);
        assert(small.initializeNew() == Result::NotReady);
        assert(storage.writes == baseWrites);
    }
    {
        auto storage = initial;
        put64(storage.bank[0], 8, UINT64_MAX - 1);
        put64(storage.bank[1], 8, UINT64_MAX);
        repairCrc(storage.bank[0]); repairCrc(storage.bank[1]);
        HzPeerJournal<3> max(storage);
        assert(max.open() == State::Ready && max.generation() == UINT64_MAX);
        assert(max.remember(update(3)) == Result::GenerationExhausted);
        assert(max.eraseExplicit(1) == Result::GenerationExhausted);
        assert(storage.writes == baseWrites);
    }
    {
        auto storage = initial;
        HzPeerJournal<3> open(storage);
        assert(open.open() == State::Ready);
        const size_t active = newest(storage);
        storage.bank[active][HzPeerJournalCore::kHeaderBytes + 8] ^= 1;
        repairCrc(storage.bank[active]); // валидный CRC не гарантирует неизменности
        assert(open.remember(update(3)) == Result::Indeterminate);
        assert(open.state() == State::Uncertain && storage.writes == baseWrites);
    }
    {
        auto storage = initial;
        HzPeerJournal<3> open(storage);
        assert(open.open() == State::Ready && open.check() == State::Ready);
        const size_t older = 1u - newest(storage);
        storage.bank[older].back() ^= 1;
        assert(open.check() == State::Uncertain);
        assert(open.remember(update(3)) == Result::NotReady && storage.writes == baseWrites);
        assert(open.open() == State::Corrupt);
    }
    {
        MemorySlots storage;
        storage.readError[0] = true;
        HzPeerJournal<3> unopened(storage);
        assert(unopened.open() == State::IoError);
        assert(unopened.initializeNew() == Result::NotReady && storage.writes == 0);
    }
}

void fuzzOpen()
{
    MemorySlots original;
    HzPeerJournal<5> seed(original);
    initialize(seed);
    for (uint32_t id = 1; id <= 3; ++id) {
        auto key = keyFor(id);
        assert(seed.remember(update(id, "fuzz", "F", key.data(), key.size())) == Result::Saved);
    }
    uint32_t random = 0x5bf03635;
    auto next = [&]() { random ^= random << 13; random ^= random >> 17; random ^= random << 5; return random; };
    for (unsigned turn = 0; turn < 4000; ++turn) {
        MemorySlots altered = original;
        auto &bytes = altered.bank[next() & 1u];
        switch (next() % 4) {
        case 0: bytes.resize(next() % (bytes.size() + 1)); break;
        case 1: bytes.push_back(static_cast<uint8_t>(next())); break;
        default:
            bytes[next() % bytes.size()] ^= static_cast<uint8_t>(1u << (next() % 8));
            if ((next() & 1u) && bytes.size() >= 4) repairCrc(bytes);
            break;
        }
        const unsigned writes = altered.writes;
        HzPeerJournal<5> candidate(altered);
        const State state = candidate.open();
        assert(altered.writes == writes); // парсер никогда не чинит данные сам
        if (state != State::Ready) {
            assert(state != State::Uninitialized);
            assert(candidate.remember(update(4)) == Result::NotReady);
            assert(candidate.initializeNew() == Result::NotReady);
            assert(altered.writes == writes);
        } else {
            // Корректный CRC не исключает осмысленную подмену данных.
            assert(candidate.count() <= 5);
        }
    }
}

void referenceSequence()
{
    struct Expected { bool exists = false; std::string name; std::array<uint8_t, 32> key{}; bool hasKey = false; };
    std::array<Expected, 51> expected{};
    MemorySlots storage;
    HzPeerJournal<30> journal(storage);
    initialize(journal);
    uint32_t random = 0x9e3779b9;
    auto next = [&]() { random ^= random << 13; random ^= random >> 17; random ^= random << 5; return random; };
    size_t count = 0;
    for (unsigned turn = 0; turn < 2500; ++turn) {
        const uint32_t id = 1 + next() % 50;
        const unsigned action = next() % 7;
        const unsigned writes = storage.writes;
        if (action == 0) {
            const Result result = journal.eraseExplicit(id);
            assert(result == (expected[id].exists ? Result::Saved : Result::Unchanged));
            if (expected[id].exists) { expected[id] = Expected{}; --count; }
        } else {
            char name[32];
            snprintf(name, sizeof(name), "peer-%u-v%u", id, action % 3);
            const bool includeName = (next() & 1u) != 0;
            const bool includeKey = (next() & 1u) != 0;
            const auto key = keyFor(id, (next() % 11 == 0) ? 1 : 0);
            const auto u = update(id, includeName ? name : nullptr, nullptr, includeKey ? key.data() : nullptr,
                                  includeKey ? key.size() : 0);
            Result result = journal.remember(u);
            Expected &e = expected[id];
            if (!e.exists && count == 30) {
                assert(result == Result::Full && storage.writes == writes);
            } else if (e.exists && includeKey && e.hasKey && e.key != key) {
                assert(result == Result::KeyConflict && storage.writes == writes);
            } else {
                const bool changed = !e.exists || (includeName && e.name != name) || (includeKey && !e.hasKey);
                assert(result == (changed ? Result::Saved : Result::Unchanged));
                if (!e.exists) { e.exists = true; ++count; }
                if (includeName) e.name = name;
                if (includeKey) { e.key = key; e.hasKey = true; }
            }
        }
        assert(journal.count() == count);
        if (turn % 11 == 0) assert(journal.open() == State::Ready);
        for (uint32_t candidate = 1; candidate <= 50; ++candidate) {
            HzSavedPeer actual;
            assert(journal.copyPeer(candidate, actual) == expected[candidate].exists);
            if (expected[candidate].exists) {
                assert(actual.id == candidate && expected[candidate].name == actual.longName);
                assert(actual.advertisedKeySize == (expected[candidate].hasKey ? 32 : 0));
                if (expected[candidate].hasKey)
                    assert(memcmp(actual.advertisedKey, expected[candidate].key.data(), 32) == 0);
            }
        }
    }
}

int main()
{
    basicAndCapacity();
    maximumCapacity();
    invalidInputsAndZeroCapacity();
    uncertainWrites();
    missingSlotAmbiguity();
    failuresAndFormat();
    fuzzOpen();
    referenceSequence();
    puts("peer journal: simulated storage only; no ESP/LittleFS/radio/security test");
}
