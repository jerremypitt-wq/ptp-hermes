// Выполняется с НАСТОЯЩИМИ NodeStore.cpp и protobuf-заголовками двух
// закреплённых вариантов; ViewController и платформа здесь лишь заглушки.
#include "horizon/HorizonMeshtasticRadio.h"
#include <cassert>
#include <cstdint>
#include <cstring>

class Recorder : public GmMeshtasticController {
public:
    int sent = 0;
    bool pkc = false;
    NodeStore &testNodes() { return meshtasticNodes(); }
    void sendTextMessage(uint32_t, uint8_t, uint8_t, uint32_t, uint32_t, bool usePkc, const char *) override
    { ++sent; pkc = usePkc; }
};

int main()
{
    Recorder adapter;
    NodeStore &store = adapter.testNodes();
    const IHzNodeSource &source = adapter;
    IHzRadioTx &tx = adapter;
    HzNodeInfo out;
    assert(!source.findNode(42, out) && source.nodeCount() == 0);

    meshtastic_User user = meshtastic_User_init_default;
    std::strcpy(user.long_name, "Alpha");
    std::strcpy(user.short_name, "A1");
    user.hw_model = static_cast<meshtastic_HardwareModel>(1);
    user.public_key.size = 32;
    user.public_key.bytes[0] = 10;
    store.upsertUser(42, 3, 1000, user, false);
    assert(source.findNode(42, out) && source.nodeCount() == 1);
    assert(out.id == 42 && out.lastHeard == 1000 && out.channel == 3 && out.hopsAway == -1);
    assert(out.hasUser && out.hasContactName && !out.hasSignal);
    assert(std::strcmp(out.longName, "Alpha") == 0 && std::strcmp(out.shortName, "A1") == 0);
    user.hw_model = meshtastic_HardwareModel_UNSET;
    store.upsertUser(42, 3, 1000, user, false);
    assert(source.findNode(42, out) && out.hasUser && !out.hasContactName);
    user.hw_model = static_cast<meshtastic_HardwareModel>(1);
    user.long_name[0] = '\0';
    store.upsertUser(42, 3, 1000, user, false);
    assert(source.findNode(42, out) && !out.hasContactName);
    std::strcpy(user.long_name, "Alpha");
    store.upsertUser(42, 3, 1000, user, false);
    assert(source.findNode(42, out) && out.hasContactName);
    const HzTextOptions opts{3, 4, 1000, 1};
    assert(tx.sendDirectText(42, opts, "one") == HzTxResult::Unknown && adapter.sent == 1 && adapter.pkc);
    store.markBadKey(42);
    assert(tx.sendDirectText(42, opts, "two") == HzTxResult::Rejected && adapter.sent == 1);
    user.public_key.bytes[0] = 11; // смена ключа снимает прежнюю отметку ошибки, но не доказывает доверие
    store.upsertUser(42, 255, 1001, user, false);
    assert(source.findNode(42, out) && out.channel == 3 && out.lastHeard == 1001);
    assert(tx.sendDirectText(42, opts, "three") == HzTxResult::Unknown && adapter.sent == 2 && adapter.pkc);

    store.updateSignal(42, -99, -2.5f);
    assert(source.findNode(42, out) && out.hasSignal && out.rssi == -99 && out.snr == -2.5f && out.hopsAway == 0);
    store.updateHops(42, 2);
    assert(source.findNode(42, out) && out.hasSignal && out.hopsAway == 2);
    store.updateLastHeard(42, 1500);
    assert(source.findNode(42, out) && out.lastHeard == 1500);
    store.upsertUnknown(99, 2, 10, 0, false, false);
    assert(source.findNode(99, out) && !out.hasUser && !out.hasContactName && !out.hasSignal);
    assert(source.nodeCount() == 2);
    struct Context { unsigned *count; bool *seen42; bool *seen99; };
    unsigned count = 0; bool seen42 = false, seen99 = false;
    Context context{&count, &seen42, &seen99};
    source.visitNodes(&context, [](const void *ctx, const HzNodeInfo &node) {
        const Context &c = *static_cast<const Context *>(ctx);
        ++*c.count;
        if (node.id == 42) *c.seen42 = true;
        if (node.id == 99) *c.seen99 = true;
    });
    assert(count == 2 && seen42 && seen99);
    store.remove(42);
    assert(!source.findNode(42, out) && out.id == 0 && out.longName[0] == '\0' && source.nodeCount() == 1);

    // Обход полной штатной таблицы без второй базы/пропусков. Это хостовая
    // проверка структуры, а не доказательство связи на 250 устройствах.
    uint64_t expectedSum = 99;
    for (uint32_t id = 1000; id < 1249; ++id) {
        store.upsertUnknown(id, 0, id, 0, false, false);
        expectedSum += id;
        assert(source.findNode(id, out) && out.id == id && out.lastHeard == id);
    }
    assert(source.nodeCount() == 250);
    unsigned total = 0; uint64_t sum = 0;
    struct Totals { unsigned *count; uint64_t *sum; } totals{&total, &sum};
    source.visitNodes(&totals, [](const void *ctx, const HzNodeInfo &node) {
        const Totals &t = *static_cast<const Totals *>(ctx);
        ++*t.count; *t.sum += node.id;
    });
    assert(total == 250 && sum == expectedSum);
}
