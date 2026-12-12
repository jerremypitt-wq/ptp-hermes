// Конструктор HorizonView подставляется непосредственно из исходника.
// MeshtasticView/ViewController и платформа — doubles; в pinned matrix
// NodeStore и protobuf настоящие. Радио и жизненный цикл реального клиента
// (особенно его callbacks после init) эта проверка НЕ моделирует.
#include "horizon/HorizonMeshtasticRadio.h"
#include <cassert>
#include <cstdint>
#include <cstring>
#include <time.h>
#include <type_traits>

static_assert(!std::is_copy_constructible<GmMeshtasticController>::value, "controller must not be copied");
static_assert(!std::is_copy_assignable<GmMeshtasticController>::value, "controller must not be copied");
static_assert(!std::is_move_constructible<GmMeshtasticController>::value, "controller address must stay stable");
static_assert(!std::is_move_assignable<GmMeshtasticController>::value, "controller address must stay stable");

struct DisplayDriverConfig {};
struct DisplayDriver {};

// Как в обеих закреплённых версиях, конструктор только сохраняет сырой
// указатель, а деструктор базового вида не удаляет контроллер. Это лишь
// тестовый двойник, не замена реального DeviceGUI или его клиентских callbacks.
class MeshtasticView {
  protected:
    ViewController *controller;
  public:
    MeshtasticView(const DisplayDriverConfig *, DisplayDriver *, ViewController *c) : controller(c) {}
    virtual ~MeshtasticView() = default;
};

class HorizonView : public MeshtasticView {
  public:
    HorizonView(const DisplayDriverConfig *cfg, DisplayDriver *driver);
    ViewController *testController() const { return controller; }
    IHzRadioTx *radioTx = nullptr;
    const IHzNodeSource *nodeSource = nullptr;
    IHzNodeWriter *nodeWriter = nullptr;
    uint8_t radioCh[8] = {1, 1, 1, 1, 1, 1, 1, 1};
    time_t bootTime = 0;
};

// @ACTUAL_CONSTRUCTOR@

static void testConstructorAndIsolation()
{
    ViewController *firstController = nullptr, *secondController = nullptr;
    {
        HorizonView first(nullptr, nullptr), second(nullptr, nullptr);
        firstController = first.testController();
        secondController = second.testController();
        assert(firstController && secondController && firstController != secondController);
        auto *firstAdapter = static_cast<GmMeshtasticController *>(firstController);
        auto *secondAdapter = static_cast<GmMeshtasticController *>(secondController);
        // Все интерфейсы каждого вида принадлежат одному контроллеру,
        // а не разным хранилищам или прежнему члену HorizonView.
        assert(first.radioTx == static_cast<IHzRadioTx *>(firstAdapter));
        assert(first.nodeSource == static_cast<IHzNodeSource *>(firstAdapter));
        assert(first.nodeWriter == static_cast<IHzNodeWriter *>(firstAdapter));
        assert(second.radioTx == static_cast<IHzRadioTx *>(secondAdapter));
        assert(second.nodeSource == static_cast<IHzNodeSource *>(secondAdapter));
        assert(second.nodeWriter == static_cast<IHzNodeWriter *>(secondAdapter));
        for (uint8_t channel : first.radioCh) assert(channel == 0);
        assert(first.nodeSource->nodeCount() == 0 && second.nodeSource->nodeCount() == 0);

        char name[] = "Alpha";
        const char shortName[] = "A1";
        const uint8_t key[32] = {7, 0, 9}; // тестовый размер, не проверенная identity
        HzRxNodeUpdate update;
        update.node = 42; update.channel = 3; update.lastHeard = 111;
        update.user.longName = {name, sizeof(name) - 1};
        update.user.shortName = {shortName, sizeof(shortName) - 1};
        update.user.hardwareModel = 1;
        update.user.publicKey = {key, sizeof(key)};
        assert(first.nodeWriter->upsertNode(update, 7, 200, nullptr, nullptr) == HzNodeWriteResult::Inserted);
        HzNodeInfo snapshot;
        assert(first.nodeSource->findNode(42, snapshot) && snapshot.id == 42 && snapshot.channel == 3);
        assert(snapshot.hasUser && snapshot.hasContactName && std::strcmp(snapshot.longName, "Alpha") == 0);
        name[0] = 'X'; // входные байты не сохраняются по указателю
        assert(first.nodeSource->findNode(42, snapshot) && std::strcmp(snapshot.longName, "Alpha") == 0);
        assert(!second.nodeSource->findNode(42, snapshot) && snapshot.id == 0);
        assert(first.radioTx->sendDirectText(42, {3, 2, 111, 1}, "hello") == HzTxResult::Unknown);
        first.nodeWriter->updateSignal(42, -99, -2.5f);
        assert(first.nodeSource->findNode(42, snapshot) && snapshot.hasSignal && snapshot.rssi == -99);

        update.node = 99;
        assert(second.nodeWriter->upsertNode(update, 7, 200, nullptr, nullptr) == HzNodeWriteResult::Inserted);
        assert(!first.nodeSource->findNode(99, snapshot));
        assert(second.nodeSource->findNode(99, snapshot) && std::strcmp(snapshot.longName, "Xlpha") == 0);
        assert(first.nodeWriter->removeNode(42) && first.nodeSource->nodeCount() == 0);
        assert(second.nodeSource->nodeCount() == 1 && second.nodeSource->findNode(99, snapshot));
    }
    // Тест не вызывал init и не регистрировал клиентские callbacks. В реальной
    // прошивке singleton не уничтожается; здесь освобождаем контроллеры лишь
    // для проверки владения и sanitizer, не утверждая безопасность teardown.
    delete firstController;
    delete secondController;
}

static void testVirtualDestruction()
{
    // База содержит запись при каждом удалении через отдельный базовый тип.
    // Sanitizer/LSan дополнительно проверяют освобождение её памяти.
    for (unsigned kind = 0; kind != 4; ++kind) {
        auto *adapter = new GmMeshtasticController;
        HzRxNodeUpdate update;
        update.node = 123; update.mode = HzNodeUpdateMode::NoUserSnapshot;
        assert(adapter->upsertNode(update, 7, 100, nullptr, nullptr) == HzNodeWriteResult::Inserted);
        switch (kind) {
        case 0: delete static_cast<ViewController *>(adapter); break;
        case 1: delete static_cast<IHzRadioTx *>(adapter); break;
        case 2: delete static_cast<IHzNodeSource *>(adapter); break;
        case 3: delete static_cast<IHzNodeWriter *>(adapter); break;
        }
    }
}

int main()
{
    testConstructorAndIsolation();
    testVirtualDestruction();
}
