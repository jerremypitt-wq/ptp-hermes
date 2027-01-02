#include "horizon_target.h"
#ifdef HORIZON_UI

#include "horizon/HorizonMeshtasticRadio.h"
#include "horizon/HorizonTimeSync.h"
#include <string.h>

namespace {
constexpr uint32_t kBroadcast = 0xFFFFFFFFu;
} // namespace

HzTxResult GmMeshtasticController::sendTextTo(uint32_t destination, const HzTextOptions &options, bool usePkc,
                                              const char *text)
{
    if (!text)
        return HzTxResult::Rejected;
    // ViewController::send() читает все DATA_PAYLOAD_LEN байтов независимо
    // от реальной длины. Исходная std::string может быть короче: копируем её
    // в полный занулённый буфер, чтобы не читать чужую память за концом строки.
    // Нужен и завершающий NUL: журнал контроллера принимает меньше 233 байт.
    char buffer[meshtastic_Constants_DATA_PAYLOAD_LEN] = {};
    size_t len = 0;
    while (len < sizeof(buffer) && text[len])
        ++len;
    if (len >= sizeof(buffer))
        return HzTxResult::Rejected;
    memcpy(buffer, text, len);
    sendTextMessage(destination, options.channel, options.hopLimit, options.timestamp, options.requestId, usePkc, buffer);
    // ViewController::sendTextMessage имеет тип void и не раскрывает, приняло
    // ли радио пакет. Не выдаём вызов метода за постановку в очередь.
    return HzTxResult::Unknown;
}

HzTxResult GmMeshtasticController::sendChannelText(const HzTextOptions &options, const char *text)
{
    return sendTextTo(kBroadcast, options, false, text);
}

HzTxResult GmMeshtasticController::sendDirectText(uint32_t peer, const HzTextOptions &options, const char *text)
{
    // Это лишь предварительный фильтр экранной базы: она не хранит полный
    // ключ и не подтверждает личность. Радио использует свою отдельную NodeDB.
    // Не отправлять в общий канал при неизвестном/неполном/плохом ключе.
    if (!peer || peer == kBroadcast)
        return HzTxResult::Rejected;
    const NodeRecord *node = nodes_.find(peer);
    if (!node || !node->hasUser || !node->hasKey || node->hasBadKey || node->user.publicKeySize != 32)
        return HzTxResult::Rejected;

    // Всегда явно требовать PKI, а не доверять автоматическому выбору режима.
    // Закреплённый Router отклоняет запрос при невозможности PKI, но внешний
    // радиомодуль может вести себя иначе. Это не проверка личности, шифрования
    // или доставки; ViewController возвращает void, поэтому ответ Unknown.
    return sendTextTo(peer, options, true, text);
}

HzTxResult GmMeshtasticController::sendPrivatePayload(uint32_t peer, uint8_t channel, uint8_t hopLimit,
                                                       const uint8_t *payload, size_t size)
{
    if (!peer || peer == kBroadcast || !payload || !size || size > meshtastic_Constants_DATA_PAYLOAD_LEN)
        return HzTxResult::Rejected;
    unsigned char buffer[meshtastic_Constants_DATA_PAYLOAD_LEN] = {};
    memcpy(buffer, payload, size);
    return send(peer, channel, hopLimit, 0, meshtastic_PortNum_PRIVATE_APP, false, true, buffer, size)
               ? HzTxResult::Queued : HzTxResult::Rejected;
}

bool GmMeshtasticController::broadcastPrivatePayload(uint8_t channel, uint8_t hopLimit,
                                                        const uint8_t *payload, size_t size)
{
    unsigned char buffer[meshtastic_Constants_DATA_PAYLOAD_LEN] = {};
    if (!payload || !size || size > sizeof(buffer)) return false;
    memcpy(buffer, payload, size);
    return send(kBroadcast, channel, hopLimit, 0, meshtastic_PortNum_PRIVATE_APP, false, false, buffer, size);
}

bool GmMeshtasticController::broadcastTime(uint8_t channel, uint8_t hopLimit, uint32_t epoch)
{
    static_assert(meshtastic_Constants_DATA_PAYLOAD_LEN >= HzTimeSync::kSize, "time sync must fit in a packet");
    // send() читает весь буфер, даже если полезная нагрузка всего 8 байт.
    unsigned char buffer[meshtastic_Constants_DATA_PAYLOAD_LEN] = {};
    HzTimeSync::encode(epoch, buffer);
    return send(kBroadcast, channel, hopLimit, 0, meshtastic_PortNum_PRIVATE_APP, false, false, buffer,
                HzTimeSync::kSize);
}

bool GmMeshtasticController::clearMessageHistory()
{
    // Both pinned LogRotate implementations return true on removal ERROR.
    // ViewController::removeTextMessages discards this result.
    return !log.clear();
}

bool GmMeshtasticController::configureOwnerNames(uint32_t node, const char *longName, const char *shortName)
{
    if (!longName || !shortName)
        return false;
    meshtastic_User user{};
#ifdef HORIZON_PACKET_LINK
    // Recognized by the pinned firmware for locally authorized name updates.
    memcpy(user.id, "HZ-DOSSIER", sizeof("HZ-DOSSIER"));
#endif
    strncpy(user.long_name, longName, sizeof(user.long_name) - 1);
    strncpy(user.short_name, shortName, sizeof(user.short_name) - 1);
    user.hw_model = meshtastic_HardwareModel_UNSET;
    // Точно как прежний путь View: не сбрасывать модель и лицензию, если
    // узел уже прислал свои сведения. Остальные поля остаются прежними нулями.
    const NodeRecord *self = nodes_.find(node);
    if (self && self->hasUser) {
        user.hw_model = self->user.hw_model;
        user.is_licensed = self->user.is_licensed;
    }
    return sendConfig(user, node);
}

HzAutoOwnerState GmMeshtasticController::autoOwnerState(uint32_t node) const
{
    // Прежний фильтр перенесён из UI к транспорту, чьё состояние используется
    // для отправки set_owner. Значения остаются непроверенными объявлениями.
    if (!node || node == kBroadcast)
        return HzAutoOwnerState::NotReady;
    const NodeRecord *self = nodes_.find(node);
    if (!self || !self->hasUser || self->user.hw_model == meshtastic_HardwareModel_UNSET ||
        self->user.long_name[0] == '\0')
        return HzAutoOwnerState::NotReady;
    return strncmp(self->user.long_name, "Meshtastic ", 11) == 0 ? HzAutoOwnerState::FactoryDefault
                                                                  : HzAutoOwnerState::AlreadyNamed;
}

HzAutoOwnerState GmMeshtasticController::tryAutoOwnerNames(uint32_t node, const char *longName, const char *shortName)
{
    if (!longName || !shortName || !longName[0] || !shortName[0])
        return HzAutoOwnerState::NotReady;
    // Не полагаемся на переопределённый предварительный запрос в подклассе:
    // перечитать именно нашу базу перед отправкой.
    const HzAutoOwnerState state = GmMeshtasticController::autoOwnerState(node);
    if (state == HzAutoOwnerState::FactoryDefault)
        (void)GmMeshtasticController::configureOwnerNames(node, longName, shortName);
    return state; // даже false нижнего API не значит «настройка применена»
}

namespace {
HzNodeInfo nodeInfo(uint32_t id, const NodeRecord &record)
{
    HzNodeInfo out;
    out.id = id;
    out.lastHeard = record.lastHeard;
    out.rssi = record.rssi;
    out.snr = record.snr;
    out.channel = record.channel;
    out.hopsAway = record.hopsAway;
    out.hasUser = record.hasUser;
    // Сохранить прежний фильтр контактов: модель UNSET считалась заглушкой,
    // даже если в записи есть текст. Это не доказательство личности узла.
    out.hasContactName = record.hasUser && record.user.hw_model != meshtastic_HardwareModel_UNSET &&
                         record.user.long_name[0] != '\0';
    out.hasSignal = record.signalDisplay != NodeSignalDisplayKind::None || record.rssi != 0;
    out.longName = record.user.long_name;
    out.shortName = record.user.short_name;
    return out;
}
} // namespace

bool GmMeshtasticController::findNode(uint32_t id, HzNodeInfo &out) const
{
    const NodeRecord *record = nodes_.find(id);
    if (!record) {
        out = HzNodeInfo{};
        return false;
    }
    out = nodeInfo(id, *record);
    return true;
}

size_t GmMeshtasticController::nodeCount() const
{
    return nodes_.size();
}

void GmMeshtasticController::visitNodes(const void *context, Visitor visitor) const
{
    if (!visitor)
        return;
    for (const auto &entry : nodes_.records()) {
        HzNodeInfo node = nodeInfo(entry.first, entry.second);
        visitor(context, node);
    }
}

namespace {
// Generated protobuf enums have non-negative values and no fixed underlying
// type. Preserve all values representable by the enum (including device-ui's
// unknown role 15), but reject out-of-range neutral codes before casting.
uint32_t enumUpperBound(uint32_t largestEnumerator)
{
    uint32_t mask = 0;
    while (mask < largestEnumerator)
        mask = (mask << 1) | 1u;
    return mask;
}

bool representableCode(int32_t value, uint32_t largestEnumerator)
{
    return value >= 0 && static_cast<uint32_t>(value) <= enumUpperBound(largestEnumerator);
}

template <size_t N> bool copyText(char (&destination)[N], const HzStringView &source)
{
    if (!source.data && source.size)
        return false;
    const size_t count = source.size < N - 1 ? source.size : N - 1;
    if (count)
        memcpy(destination, source.data, count);
    destination[count] = '\0';
    return true;
}

template <size_t N> bool copyBytes(uint8_t (&destination)[N], const HzBytesView &source)
{
    if (source.size > N || (!source.data && source.size))
        return false;
    if (source.size)
        memcpy(destination, source.data, source.size);
    return true;
}

bool makeUser(const HzRxNodeUser &source, meshtastic_User &destination)
{
    if (!copyText(destination.id, source.id) || !copyText(destination.long_name, source.longName) ||
        !copyText(destination.short_name, source.shortName) ||
        !copyBytes(destination.macaddr, source.hardwareAddress) ||
        !copyBytes(destination.public_key.bytes, source.publicKey))
        return false;
    destination.hw_model = static_cast<meshtastic_HardwareModel>(source.hardwareModel);
    destination.role = static_cast<meshtastic_Config_DeviceConfig_Role>(source.role);
    destination.is_licensed = source.licensed;
    destination.public_key.size = static_cast<decltype(destination.public_key.size)>(source.publicKey.size);
    destination.has_is_unmessagable = source.hasUnmessageable;
    destination.is_unmessagable = source.unmessageable;
    return true;
}

HzNodeWriteResult writeResult(const NodeMutation &mutation)
{
    if (mutation.kind == NodeMutationKind::Inserted)
        return HzNodeWriteResult::Inserted;
    if (mutation.kind == NodeMutationKind::Updated)
        return HzNodeWriteResult::Updated;
    return HzNodeWriteResult::Unchanged;
}
} // namespace

HzNodeWriteResult GmMeshtasticController::upsertNode(const HzRxNodeUpdate &update, uint32_t localNode, uint32_t now,
                                                      void *context, BeforeEvict beforeEvict)
{
    if (update.mode != HzNodeUpdateMode::UserSnapshot && update.mode != HzNodeUpdateMode::NoUserSnapshot &&
        update.mode != HzNodeUpdateMode::UserOnly)
        return HzNodeWriteResult::Invalid;

    const NodeRecord *previous = nodes_.find(update.node);
    // Основной гард находится в View (он ещё отмечает живой приём). Здесь
    // дополнительно запрещаем случайно затереть запись прямым вызовом writer.
    if (update.onlyIfMissing && previous)
        return HzNodeWriteResult::Unchanged;
    if (!representableCode(update.user.role, static_cast<uint32_t>(_meshtastic_Config_DeviceConfig_Role_MAX)) ||
        (update.mode != HzNodeUpdateMode::NoUserSnapshot &&
         !representableCode(update.user.hardwareModel, static_cast<uint32_t>(_meshtastic_HardwareModel_MAX))))
        return HzNodeWriteResult::Invalid;

    // Проверяем и копируем заимствованные поля до изменения базы.
    // Ошибка не меняет существующие записи.
    meshtastic_User user{};
    if (update.mode != HzNodeUpdateMode::NoUserSnapshot && !makeUser(update.user, user))
        return HzNodeWriteResult::Invalid;

    uint32_t lastHeard = update.lastHeard;
    bool viaMqtt = update.viaGateway;
    if (update.mode == HzNodeUpdateMode::UserOnly) {
        lastHeard = previous ? previous->lastHeard : now;
        viaMqtt = previous ? previous->viaMqtt : false;
    }
    if (!lastHeard)
        lastHeard = now;

    // Все собеседники личек должны быть защищены, включая закрытые и те,
    // которые уже вытеснены из RAM истории. Пока ни RAM, ни окончание
    // восстановления журнала контроллера не доказывают ПОЛНОТУ списка личек.
    // Поэтому нельзя считать ни одного кандидата заведомо незащищённым:
    // при полном кэше отклоняем новую запись без удаления и callback.
    // Если собственная запись уже есть, она тоже сохраняется даже при
    // неизвестном ID; ещё не попавшая запись может получить Full.
    (void)localNode;
    (void)context;
    (void)beforeEvict;
    if (!previous && nodes_.size() >= MAX_NUM_NODES_VIEW)
        return HzNodeWriteResult::Full;
    if (update.mode == HzNodeUpdateMode::NoUserSnapshot) {
        // Этот callback — явный снимок без user, не синтетический callback
        // из packetReceived. Сохраняем поведение старого upsertUnknown.
        return writeResult(nodes_.upsertUnknown(update.node, update.channel, lastHeard,
                                                static_cast<uint8_t>(update.user.role), update.hasKey, viaMqtt));
    }
    return writeResult(nodes_.upsertUser(update.node, update.channel, lastHeard, user, viaMqtt));
}

void GmMeshtasticController::updatePosition(const HzRxPosition &position)
{
    NodePosition pos;
    pos.known = true;
    pos.latitude = position.latitude;
    pos.longitude = position.longitude;
    pos.altitude = position.altitude;
    pos.satellites = position.satellites;
    pos.precision = position.precision;
    nodes_.updatePosition(position.node, pos);
}

void GmMeshtasticController::updateMetrics(const HzRxDeviceMetrics &metrics)
{
    meshtastic_DeviceMetrics value{};
    value.has_battery_level = metrics.hasBatteryLevel;
    value.battery_level = metrics.batteryLevel;
    value.has_voltage = metrics.hasVoltage;
    value.voltage = metrics.voltage;
    value.has_channel_utilization = metrics.hasChannelUtilization;
    value.channel_utilization = metrics.channelUtilization;
    value.has_air_util_tx = metrics.hasAirUtilTx;
    value.air_util_tx = metrics.airUtilTx;
    nodes_.updateDeviceMetrics(metrics.node, value);
}

void GmMeshtasticController::updateSignal(uint32_t node, int32_t rssi, float snr)
{
    nodes_.updateSignal(node, rssi, snr);
}

void GmMeshtasticController::updateHops(uint32_t node, uint8_t hops)
{
    nodes_.updateHops(node, static_cast<int8_t>(hops));
}

void GmMeshtasticController::updateLastHeard(uint32_t node, uint32_t timestamp)
{
    nodes_.updateLastHeard(node, timestamp);
}

bool GmMeshtasticController::removeNode(uint32_t node)
{
    return nodes_.remove(node).kind == NodeMutationKind::Removed;
}

#endif // HORIZON_UI
