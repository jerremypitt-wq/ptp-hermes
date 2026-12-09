#pragma once
#include "horizon_target.h"

#ifdef HORIZON_UI
#include "horizon/IHzRadioRx.h"
#include "meshtastic/mesh.pb.h"
#include "meshtastic/telemetry.pb.h"

// Преобразование callback'ов существующего контроллера. Сам контроллер всё
// ещё декодирует Meshtastic и вызывает новые события; это не Native-бэкенд.
namespace GmMeshtasticRx {
void text(IHzRadioRx &sink, uint32_t from, uint32_t to, uint8_t channel, const char *message,
          uint32_t &timestamp, bool restored, const HzRxPacketAuth &transportAuth = HzRxPacketAuth{});
bool privatePayload(IHzRadioRx &sink, const meshtastic_MeshPacket &packet, bool authenticated = false);
HzNodeWriteResult userSnapshot(IHzRadioRx &sink, uint32_t node, uint8_t channel, uint32_t lastHeard,
                               const meshtastic_User &user);
HzNodeWriteResult noUserSnapshot(IHzRadioRx &sink, uint32_t node, uint8_t channel, uint32_t lastHeard,
                                 uint8_t role, bool hasKey, bool viaMqtt);
HzNodeWriteResult userUpdate(IHzRadioRx &sink, uint32_t node, uint8_t channel, const meshtastic_User &user);
void deviceMetrics(IHzRadioRx &sink, uint32_t node, const meshtastic_DeviceMetrics &metrics);
} // namespace GmMeshtasticRx
#endif // HORIZON_UI
