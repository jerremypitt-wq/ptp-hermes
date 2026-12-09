#include "horizon_target.h"
#ifdef HORIZON_UI

#include "horizon/HorizonMeshtasticRx.h"
#include <string.h>

namespace {
size_t boundedLength(const char *text, size_t capacity)
{
    size_t len = 0;
    while (len < capacity && text[len])
        ++len;
    return len;
}

HzRxNodeUser nodeUser(const meshtastic_User &user)
{
    HzRxNodeUser out;
    out.id = {user.id, boundedLength(user.id, sizeof(user.id))};
    out.longName = {user.long_name, boundedLength(user.long_name, sizeof(user.long_name))};
    out.shortName = {user.short_name, boundedLength(user.short_name, sizeof(user.short_name))};
    out.hardwareAddress = {user.macaddr, sizeof(user.macaddr)};
    out.hardwareModel = static_cast<int32_t>(user.hw_model);
    out.role = static_cast<int32_t>(user.role);
    out.licensed = user.is_licensed;
    // Размер проверит writer до обращения к данным и до вытеснения узла.
    out.publicKey = {user.public_key.bytes, user.public_key.size};
    out.hasUnmessageable = user.has_is_unmessagable;
    out.unmessageable = user.is_unmessagable;
    return out;
}
} // namespace

HzNodeWriteResult GmMeshtasticRx::userSnapshot(IHzRadioRx &sink, uint32_t node, uint8_t channel,
                                                uint32_t lastHeard, const meshtastic_User &user)
{
    HzRxNodeUpdate event;
    event.node = node;
    event.channel = channel;
    event.lastHeard = lastHeard;
    event.mode = HzNodeUpdateMode::UserSnapshot;
    event.user = nodeUser(user);
    // Апстримный packetReceived создаёт такую запись при каждом пакете;
    // в форке она не вызывается для известных узлов. Сохранить старый гард.
    event.onlyIfMissing = user.hw_model == meshtastic_HardwareModel_UNSET &&
                          strncmp(user.long_name, "Meshtastic ", 11) == 0;
    return sink.onRadioNode(event);
}

HzNodeWriteResult GmMeshtasticRx::noUserSnapshot(IHzRadioRx &sink, uint32_t node, uint8_t channel,
                                                  uint32_t lastHeard, uint8_t role, bool hasKey, bool viaMqtt)
{
    HzRxNodeUpdate event;
    event.node = node;
    event.channel = channel;
    event.lastHeard = lastHeard;
    event.mode = HzNodeUpdateMode::NoUserSnapshot;
    event.user.role = role;
    event.hasKey = hasKey;
    event.viaGateway = viaMqtt;
    return sink.onRadioNode(event);
}

HzNodeWriteResult GmMeshtasticRx::userUpdate(IHzRadioRx &sink, uint32_t node, uint8_t channel,
                                              const meshtastic_User &user)
{
    HzRxNodeUpdate event;
    event.node = node;
    event.channel = channel;
    event.mode = HzNodeUpdateMode::UserOnly;
    event.user = nodeUser(user);
    return sink.onRadioNode(event);
}

void GmMeshtasticRx::deviceMetrics(IHzRadioRx &sink, uint32_t node, const meshtastic_DeviceMetrics &metrics)
{
    HzRxDeviceMetrics event;
    event.node = node;
    event.hasBatteryLevel = metrics.has_battery_level;
    event.batteryLevel = metrics.battery_level;
    event.hasVoltage = metrics.has_voltage;
    event.voltage = metrics.voltage;
    event.hasChannelUtilization = metrics.has_channel_utilization;
    event.channelUtilization = metrics.channel_utilization;
    event.hasAirUtilTx = metrics.has_air_util_tx;
    event.airUtilTx = metrics.air_util_tx;
    sink.onRadioMetrics(event);
}

void GmMeshtasticRx::text(IHzRadioRx &sink, uint32_t from, uint32_t to, uint8_t channel, const char *message,
                          uint32_t &timestamp, bool restored, const HzRxPacketAuth &transportAuth)
{
    HzRxText event{from, to, channel, message, timestamp, restored, transportAuth};
    sink.onRadioText(event);
    // ViewController пишет сообщение в свой журнал ПОСЛЕ callback и использует
    // эту метку. Поэтому изменение времени обязательно вернуть вызывающему.
    timestamp = event.timestamp;
}

bool GmMeshtasticRx::privatePayload(IHzRadioRx &sink, const meshtastic_MeshPacket &packet, bool authenticated)
{
    // Не читать union до проверки discriminator и не разбирать другой порт.
    if (packet.which_payload_variant != meshtastic_MeshPacket_decoded_tag ||
        packet.decoded.portnum != meshtastic_PortNum_PRIVATE_APP ||
        packet.decoded.payload.size > sizeof(packet.decoded.payload.bytes))
        return false;
    const HzRxPrivatePayload event{packet.from, packet.to, packet.channel, packet.decoded.payload.bytes,
                                   packet.decoded.payload.size, authenticated};
    return sink.onRadioPrivatePayload(event);
}

#endif // HORIZON_UI
