#include "horizon_target.h" // профиль сборки; сам кэш от флагов платы не зависит
#include "horizon/HzMemoryNodeCache.h"
#include <string.h>

namespace {
// Все поля проверяются и копируются во временный объект до изменения кэша.
// Входная строка может ссылаться на существующую запись этого же кэша.
template <size_t N> bool copyText(char (&destination)[N], const HzStringView &source)
{
    if (source.size >= N || (!source.data && source.size))
        return false;
    if (source.size && memchr(source.data, '\0', source.size))
        return false; // не терять невидимый суффикс
    if (source.size)
        memcpy(destination, source.data, source.size);
    return true; // destination заранее обнулён
}

template <size_t N> bool copyBytes(uint8_t (&destination)[N], const HzBytesView &source)
{
    if (source.size > N || (!source.data && source.size))
        return false;
    if (source.size)
        memcpy(destination, source.data, source.size);
    return true;
}

bool makeUser(const HzRxNodeUser &source, HzMemoryNodeUser &destination)
{
    if (!copyText(destination.id, source.id) || !copyText(destination.longName, source.longName) ||
        !copyText(destination.shortName, source.shortName) ||
        !copyBytes(destination.hardwareAddress, source.hardwareAddress) ||
        !copyBytes(destination.advertisedPublicKey, source.publicKey))
        return false;
    destination.hardwareAddressSize = static_cast<uint8_t>(source.hardwareAddress.size);
    destination.advertisedPublicKeySize = static_cast<uint8_t>(source.publicKey.size);
    destination.hardwareModel = source.hardwareModel;
    destination.role = source.role;
    destination.licensed = source.licensed;
    destination.hasUnmessageable = source.hasUnmessageable;
    destination.unmessageable = source.unmessageable;
    return true;
}

bool sameUser(const HzMemoryNodeUser &left, const HzMemoryNodeUser &right)
{
    return memcmp(left.id, right.id, sizeof(left.id)) == 0 &&
           memcmp(left.longName, right.longName, sizeof(left.longName)) == 0 &&
           memcmp(left.shortName, right.shortName, sizeof(left.shortName)) == 0 &&
           memcmp(left.hardwareAddress, right.hardwareAddress, sizeof(left.hardwareAddress)) == 0 &&
           memcmp(left.advertisedPublicKey, right.advertisedPublicKey, sizeof(left.advertisedPublicKey)) == 0 &&
           left.hardwareAddressSize == right.hardwareAddressSize &&
           left.advertisedPublicKeySize == right.advertisedPublicKeySize &&
           left.hardwareModel == right.hardwareModel && left.role == right.role && left.licensed == right.licensed &&
           left.hasUnmessageable == right.hasUnmessageable && left.unmessageable == right.unmessageable;
}

// upsert меняет только эти поля; позиция и метрики сохраняются отдельно.
bool sameUpdatedFields(const HzMemoryNodeSnapshot &left, const HzMemoryNodeSnapshot &right)
{
    return left.id == right.id && left.lastHeard == right.lastHeard && left.channel == right.channel &&
           left.hasUser == right.hasUser && left.hasKeyHint == right.hasKeyHint && left.viaGateway == right.viaGateway &&
           sameUser(left.user, right.user);
}
} // namespace

HzMemoryNodesDetail::Slot *HzMemoryNodeCacheCore::findSlot(uint32_t id)
{
    for (size_t i = 0; i < capacity_; ++i)
        if (slots_[i].used && slots_[i].node.id == id)
            return &slots_[i];
    return nullptr;
}

const HzMemoryNodesDetail::Slot *HzMemoryNodeCacheCore::findSlot(uint32_t id) const
{
    for (size_t i = 0; i < capacity_; ++i)
        if (slots_[i].used && slots_[i].node.id == id)
            return &slots_[i];
    return nullptr;
}

HzNodeInfo HzMemoryNodeCacheCore::info(const HzMemoryNodeSnapshot &node)
{
    HzNodeInfo out;
    out.id = node.id;
    out.lastHeard = node.lastHeard;
    out.rssi = node.rssi;
    out.snr = node.snr;
    out.channel = node.channel;
    out.hopsAway = node.hopsAway;
    out.hasUser = node.hasUser;
    // У независимого кэша нет Meshtastic-значения UNSET. Это лишь критерий
    // отображения непустого имени, НЕ проверка модели или личности.
    out.hasContactName = node.hasUser && node.user.longName[0] != '\0';
    out.hasSignal = node.hasSignal;
    out.longName = node.user.longName;
    out.shortName = node.user.shortName;
    return out;
}

bool HzMemoryNodeCacheCore::findNode(uint32_t id, HzNodeInfo &out) const
{
    const auto *slot = findSlot(id);
    if (!slot) {
        out = HzNodeInfo{};
        return false;
    }
    out = info(slot->node);
    return true;
}

void HzMemoryNodeCacheCore::visitNodes(const void *context, Visitor visitor) const
{
    if (!visitor)
        return;
    for (size_t i = 0; i < capacity_; ++i) {
        if (slots_[i].used) {
            const HzNodeInfo node = info(slots_[i].node);
            visitor(context, node);
        }
    }
}

bool HzMemoryNodeCacheCore::copyNode(uint32_t id, HzMemoryNodeSnapshot &out) const
{
    const auto *slot = findSlot(id);
    if (!slot) {
        out = HzMemoryNodeSnapshot{};
        return false;
    }
    out = slot->node;
    return true;
}

HzNodeWriteResult HzMemoryNodeCacheCore::upsertNode(const HzRxNodeUpdate &update, uint32_t localNode, uint32_t now,
                                                    void *context, BeforeEvict beforeEvict)
{
    // Пока вытеснения нет, localNode и callback не используются; ни одна
    // существующая запись, в том числе собственная, не удаляется при Full.
    (void)localNode;
    (void)context;
    (void)beforeEvict;
    if (!update.node || update.node == UINT32_MAX ||
        (update.mode != HzNodeUpdateMode::UserSnapshot && update.mode != HzNodeUpdateMode::NoUserSnapshot &&
         update.mode != HzNodeUpdateMode::UserOnly))
        return HzNodeWriteResult::Invalid;

    auto *slot = findSlot(update.node);
    if (slot && update.onlyIfMissing)
        return HzNodeWriteResult::Unchanged;

    HzMemoryNodeUser user{};
    if (update.mode == HzNodeUpdateMode::NoUserSnapshot) {
        user.role = update.user.role;
    } else if (!makeUser(update.user, user)) {
        return HzNodeWriteResult::Invalid;
    }

    HzMemoryNodeSnapshot next = slot ? slot->node : HzMemoryNodeSnapshot{};
    next.id = update.node;
    next.user = user;
    next.hasUser = update.mode != HzNodeUpdateMode::NoUserSnapshot;
    next.hasKeyHint = next.hasUser ? user.advertisedPublicKeySize != 0 : update.hasKey;
    if (update.mode == HzNodeUpdateMode::NoUserSnapshot) {
        next.viaGateway = update.viaGateway;
        // Снимок без пользователя повторяет поведение текущего кэша: канал
        // и время существующей записи сохраняются; user-сведения очищаются.
        if (!slot) {
            if (update.channel < kChannelCount)
                next.channel = update.channel;
            next.lastHeard = update.lastHeard ? update.lastHeard : now;
        }
    } else {
        if (update.channel < kChannelCount)
            next.channel = update.channel;
        if (update.mode == HzNodeUpdateMode::UserOnly) {
            next.lastHeard = slot && slot->node.lastHeard ? slot->node.lastHeard : now;
            next.viaGateway = slot ? slot->node.viaGateway : false;
        } else {
            next.lastHeard = update.lastHeard ? update.lastHeard : now;
            next.viaGateway = update.viaGateway;
        }
    }

    if (slot) {
        if (sameUpdatedFields(slot->node, next))
            return HzNodeWriteResult::Unchanged;
        slot->node = next;
        return HzNodeWriteResult::Updated;
    }
    for (size_t i = 0; i < capacity_; ++i) {
        if (!slots_[i].used) {
            slots_[i].node = next;
            slots_[i].used = true;
            ++count_;
            return HzNodeWriteResult::Inserted;
        }
    }
    return HzNodeWriteResult::Full;
}

void HzMemoryNodeCacheCore::updatePosition(const HzRxPosition &position)
{
    auto *slot = findSlot(position.node);
    if (!slot)
        return;
    auto &out = slot->node.position;
    out.latitude = position.latitude;
    out.longitude = position.longitude;
    out.altitude = position.altitude;
    out.satellites = position.satellites;
    out.precision = position.precision;
    out.known = true; // 0,0 — допустимая координата; политика ещё не утверждена
}

void HzMemoryNodeCacheCore::updateMetrics(const HzRxDeviceMetrics &metrics)
{
    auto *slot = findSlot(metrics.node);
    if (!slot)
        return;
    auto &out = slot->node.metrics;
    if (metrics.hasBatteryLevel) { out.hasBatteryLevel = true; out.batteryLevel = metrics.batteryLevel; }
    if (metrics.hasVoltage) { out.hasVoltage = true; out.voltage = metrics.voltage; }
    if (metrics.hasChannelUtilization) {
        out.hasChannelUtilization = true; out.channelUtilization = metrics.channelUtilization;
    }
    if (metrics.hasAirUtilTx) { out.hasAirUtilTx = true; out.airUtilTx = metrics.airUtilTx; }
}

void HzMemoryNodeCacheCore::updateSignal(uint32_t node, int32_t rssi, float snr)
{
    auto *slot = findSlot(node);
    if (!slot)
        return;
    slot->node.rssi = rssi;
    slot->node.snr = snr;
    slot->node.hopsAway = 0;
    slot->node.hasSignal = true;
}

void HzMemoryNodeCacheCore::updateHops(uint32_t node, uint8_t hops)
{
    // HzNodeInfo использует int8_t с -1 для неизвестного значения.
    if (hops > INT8_MAX)
        return;
    auto *slot = findSlot(node);
    if (!slot)
        return;
    slot->node.hopsAway = static_cast<int8_t>(hops);
    slot->node.hasSignal = true;
}

void HzMemoryNodeCacheCore::updateLastHeard(uint32_t node, uint32_t timestamp)
{
    auto *slot = findSlot(node);
    if (slot)
        slot->node.lastHeard = timestamp;
}

bool HzMemoryNodeCacheCore::removeNode(uint32_t node)
{
    auto *slot = findSlot(node);
    if (!slot)
        return false;
    slot->node = HzMemoryNodeSnapshot{};
    slot->used = false;
    --count_;
    return true;
}
