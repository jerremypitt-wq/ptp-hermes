#pragma once

#include "horizon/IHzNodeSource.h"
#include "horizon/IHzNodeWriter.h"
#include <array>
#include <stddef.h>
#include <stdint.h>

// Экспериментальный оперативный кэш, НЕ подключённый к HorizonView/радио.
// Ни одна из его записей не подтверждает личность, право доступа или ключ.
// Предельные размеры взяты из текущего интерфейса, а не из нового протокола.
struct HzMemoryNodeUser {
    static constexpr size_t kIdBytes = 15;
    static constexpr size_t kLongNameBytes = 39;
    static constexpr size_t kShortNameBytes = 4;
    static constexpr size_t kHardwareAddressBytes = 6;
    static constexpr size_t kPublicKeyBytes = 32;

    char id[kIdBytes + 1]{};
    char longName[kLongNameBytes + 1]{};
    char shortName[kShortNameBytes + 1]{};
    uint8_t hardwareAddress[kHardwareAddressBytes]{};
    // Заявленный открытый ключ — непроверенные байты, НЕ хранилище доверия.
    uint8_t advertisedPublicKey[kPublicKeyBytes]{};
    int32_t hardwareModel = 0; // непрозрачный код источника
    int32_t role = 0;          // непрозрачный код источника
    uint8_t hardwareAddressSize = 0;
    uint8_t advertisedPublicKeySize = 0;
    bool licensed = false;
    bool hasUnmessageable = false;
    bool unmessageable = false;
};

struct HzMemoryNodePosition {
    int32_t latitude = 0, longitude = 0, altitude = 0;
    uint32_t satellites = 0, precision = 0;
    bool known = false;
};

struct HzMemoryNodeMetrics {
    uint32_t batteryLevel = 0;
    float voltage = 0, channelUtilization = 0, airUtilTx = 0;
    bool hasBatteryLevel = false, hasVoltage = false;
    bool hasChannelUtilization = false, hasAirUtilTx = false;
};

// Копия сведений для диагностики/будущего транспорта; ключ и все остальные
// поля непроверены. Копия не содержит ссылок на память источника.
struct HzMemoryNodeSnapshot {
    uint32_t id = 0, lastHeard = 0;
    int32_t rssi = 0;
    float snr = 0;
    HzMemoryNodePosition position;
    HzMemoryNodeMetrics metrics;
    HzMemoryNodeUser user;
    uint8_t channel = 0;
    int8_t hopsAway = -1;
    bool hasUser = false;
    bool hasKeyHint = false; // только заявление источника; НЕ проверенный ключ
    bool viaGateway = false;
    bool hasSignal = false;
};

namespace HzMemoryNodesDetail {
struct Slot {
    bool used = false;
    HzMemoryNodeSnapshot node;
};
template <size_t Capacity> struct Storage {
    std::array<Slot, Capacity> slots{};
};
} // namespace HzMemoryNodesDetail

// Реализация без heap, ОС, файлов, LVGL и protobuf. Адреса строк стабильны до
// изменения/удаления записи или уничтожения объекта; обход синхронный и не
// потокобезопасен. При заполнении новые записи отклоняются: выборочное
// вытеснение с защитой всех личных диалогов для нового стека не реализовано.
class HzMemoryNodeCacheCore : public IHzNodeSource, public IHzNodeWriter
{
  public:
    static constexpr size_t kMaximumCapacity = 250; // лимит кэша, не ёмкость сети
    static constexpr uint8_t kChannelCount = 8;    // текущий UI; не формат HzMesh

    HzMemoryNodeCacheCore(const HzMemoryNodeCacheCore &) = delete;
    HzMemoryNodeCacheCore &operator=(const HzMemoryNodeCacheCore &) = delete;
    HzMemoryNodeCacheCore(HzMemoryNodeCacheCore &&) = delete;
    HzMemoryNodeCacheCore &operator=(HzMemoryNodeCacheCore &&) = delete;

    size_t capacity() const { return capacity_; }
    bool findNode(uint32_t id, HzNodeInfo &out) const override;
    size_t nodeCount() const override { return count_; }
    void visitNodes(const void *context, Visitor visitor) const override;
    bool copyNode(uint32_t id, HzMemoryNodeSnapshot &out) const;

    HzNodeWriteResult upsertNode(const HzRxNodeUpdate &update, uint32_t localNode, uint32_t now,
                                void *context, BeforeEvict beforeEvict) override;
    void updatePosition(const HzRxPosition &position) override;
    void updateMetrics(const HzRxDeviceMetrics &metrics) override;
    void updateSignal(uint32_t node, int32_t rssi, float snr) override;
    void updateHops(uint32_t node, uint8_t hops) override;
    void updateLastHeard(uint32_t node, uint32_t timestamp) override;
    bool removeNode(uint32_t node) override;

  protected:
    HzMemoryNodeCacheCore(HzMemoryNodesDetail::Slot *slots, size_t capacity) : slots_(slots), capacity_(capacity) {}

  private:
    HzMemoryNodesDetail::Slot *findSlot(uint32_t id);
    const HzMemoryNodesDetail::Slot *findSlot(uint32_t id) const;
    static HzNodeInfo info(const HzMemoryNodeSnapshot &node);

    HzMemoryNodesDetail::Slot *slots_;
    const size_t capacity_;
    size_t count_ = 0;
};

// Буфер принадлежит экземпляру и инициализируется раньше ядра кэша; указатели
// интерфейсов не переживают объект. Capacity задаётся явно (0..250). На ESP
// большой экземпляр нельзя создавать на стеке задачи: размещение и бюджет RAM
// ещё предстоит проверить на устройстве. Текущая прошивка его не создаёт.
template <size_t Capacity>
class HzMemoryNodeCache final : private HzMemoryNodesDetail::Storage<Capacity>, public HzMemoryNodeCacheCore
{
    static_assert(Capacity <= kMaximumCapacity, "node cache capacity exceeds its experimental limit");
    using Storage = HzMemoryNodesDetail::Storage<Capacity>;

  public:
    HzMemoryNodeCache() : Storage(), HzMemoryNodeCacheCore(this->slots.data(), Capacity) {}
};
