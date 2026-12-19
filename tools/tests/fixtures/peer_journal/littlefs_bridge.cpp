// C ABI для host-теста реального littlefs-python; не входит в прошивку.
#include "horizon/HzPeerJournal.h"
#include <cstring>

using ReadCallback = int (*)(void *, uint8_t, uint8_t *, size_t, size_t *);
using WriteCallback = int (*)(void *, uint8_t, const uint8_t *, size_t);

class CallbackSlots final : public IHzPeerSlots
{
  public:
    CallbackSlots(ReadCallback reader, WriteCallback writer, void *context) : reader_(reader), writer_(writer), context_(context) {}
    Read read(uint8_t slot, uint8_t *buffer, size_t capacity, size_t &used) override
    {
        used = 0;
        const int result = reader_(context_, slot, buffer, capacity, &used);
        switch (result) {
        case 0: return Read::Found;
        case 1: return Read::Missing;
        case 2: return Read::TooLarge;
        default: return Read::Error;
        }
    }
    Write replace(uint8_t slot, const uint8_t *bytes, size_t size) override
    {
        return writer_(context_, slot, bytes, size) == 0 ? Write::Durable : Write::Indeterminate;
    }

  private:
    ReadCallback reader_;
    WriteCallback writer_;
    void *context_;
};
struct TestHandle {
    CallbackSlots slots;
    HzPeerJournal<8> journal;
    TestHandle(ReadCallback read, WriteCallback write, void *context) : slots(read, write, context), journal(slots) {}
};

extern "C" {
void *hz_test_create(ReadCallback read, WriteCallback write, void *context)
{
    if (!read || !write) return nullptr;
    return new TestHandle(read, write, context); // выделение только в host-мосте
}
void hz_test_destroy(void *h) { delete static_cast<TestHandle *>(h); }
int hz_test_open(void *h) { return static_cast<int>(static_cast<TestHandle *>(h)->journal.open()); }
int hz_test_init(void *h) { return static_cast<int>(static_cast<TestHandle *>(h)->journal.initializeNew()); }
int hz_test_remember(void *h, uint32_t id, const char *name, const uint8_t *key)
{
    HzPeerUpdate update;
    update.id = id;
    update.longName = {name, name ? strlen(name) : 0};
    update.advertisedKey = {key, key ? 32u : 0u};
    return static_cast<int>(static_cast<TestHandle *>(h)->journal.remember(update));
}
int hz_test_contains(void *h, uint32_t id, const uint8_t *expectedKey)
{
    HzSavedPeer result;
    if (!static_cast<TestHandle *>(h)->journal.copyPeer(id, result)) return 0;
    return result.advertisedKeySize == 32 && memcmp(result.advertisedKey, expectedKey, 32) == 0 ? 1 : -1;
}
size_t hz_test_count(void *h) { return static_cast<TestHandle *>(h)->journal.count(); }
}
