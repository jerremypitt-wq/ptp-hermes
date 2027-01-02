#!/usr/bin/env python3
"""Оверлей ПДА «Горизонт» поверх дерева прошивки Meshtastic.

Копирование файлов + точечные патчи FSCommon.h, NodeDB.cpp,
NodeDBLegacyMigration.cpp, WarmNodeStore.cpp, CryptoEngine.cpp и
TextMessageModule.cpp - БЕЗ правок platformio.ini и БЕЗ форка прошивки.
Оригиналы сохраняются в .stock-horizon;
неизвестный исходник или повреждённая копия останавливают наложение.
Сборка после наложения - стоковым env Meshtastic для нужной панели Elecrow.
Раньше это был 3.5", теперь проект живёт на планшетах: env и класс панели
активные панели выбираются флагом --panel (35/50); 7.0" временно отключена.

Что копируется (подробности в fw/README.md):
 1. src/horizon/*.h|*.cpp|*.c       -> <fw>/src/horizon/
 2. fw/vendor/**                     -> <fw>/src/horizon/** (NodeStore, с подпапками)
 3. variants/elecrow-adv-{35,50,70}/config.h -> <fw>/src/horizon/config.h (класс панели)
 4. fw/horizon_target_firmware.h      -> <fw>/src/horizon/horizon_target.h (вкус!)
 5. fw/tftSetup_horizon.cpp          -> <fw>/src/graphics/tftSetup.cpp (бекап .stock)
 6. FSCommon.h: не форматировать ФС при сбое монтирования (с бекапом).
 7. NodeDB, миграция и WarmNodeStore: ограничение вытеснения и проверка
    загрузки/записи (с бекапом исходников; не гарантия сохранности данных).
 8. Убрать конкретные выводы части общего ключа PKI и текста из журнала радио.
    Другие логи и открытая история остаются, внешнее UART-радио не меняется.
 9. Boot-заливка в установленном device-ui: зелёный -> чёрный (идемпотентно).

Использование (Windows, PowerShell, из клона прошивки на теге v2.8.1):
  pio pkg install -e elecrow-adv-35-tft
  python C:\\path\\to\\ptp-horizon\\fw\\overlay.py --fw . --panel 35 --env elecrow-adv-35-tft
  pio run -e elecrow-adv-35-tft

Откат: overlay.py --fw . --revert
"""
import argparse
import glob
import hashlib
import os
import shutil
import sys
import tempfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FW_PIN_TAG = "v2.8.1"
DEVICEUI_PIN = "f77bb709cd83449467520d14344308c63690b624"  # device-ui в прошивке v2.8.1
# Стоковые env Meshtastic, которые умеют панели Elecrow series Advance.
# 3.5" - старый отдельный env, 5"/7" - общий env с CROW_SELECT.
ENVS = {
    "35": "elecrow-adv-35-tft",
    "50": "elecrow-adv1-43-50-70-tft",
    "70": "elecrow-adv1-43-50-70-tft",
}
# Свои env Горизонта (в его platformio.ini): три отдельные сборки - три разные
# прошивки, а не один образ с рантайм-выбором панели. Внутри env разница
# только в -D HORIZON_PANEL_* и -I variants/...; собранный образ надо лить
# ТОЛЬКО на свою диагональ.
HORIZON_ENVS = {
    "35": "elecrow-adv-35-horizon",
    "50": "elecrow-adv-50-horizon",
    "70": "elecrow-adv-70-horizon",
}
VARIANTS = {
    "35": "elecrow-adv-35",
    "50": "elecrow-adv-50",
    "70": "elecrow-adv-70",
}
PANEL = "35"
ENV = ENVS[PANEL]


def detect_panel(path):
    """Панель по пути каталога сборки PIO (.pio/build/<env>).

    build.py зовёт оверлей ПОСЛЕ 'pio pkg install', но панель нужна уже при
    копировании config.h. Читаем из имени env, чтобы не гадать: env содержит
    «-35-», «-50-» или «-70-». Не нашли - None (тогда решает --panel).
    """
    low = os.path.basename(os.path.normpath(path)).lower()
    # Общий env стоковой прошивки (elecrow-adv1-43-50-70-tft) обслуживает
    # сразу 4.3/5.0/7.0 и панель по имени не определить - не угадываем.
    if "-43-50-70" in low:
        return None
    for key in ("35", "50", "70"):
        if f"-{key}-" in low or low.endswith(f"-{key}"):
            return key
    return None

BOOT_OLD = "color565(0x3D, 0xDA, 0x83)"
BOOT_NEW = "color565(0x00, 0x00, 0x00)"
FS_OLD = b"#define FSBegin() FSCom.begin(true) // format on failure"
FS_SAFE = b"#define FSBegin() FSCom.begin(false) // Horizon: preserve user data on mount failure"

# Проверяем не только кусок для замены: иначе изменённый апстрим мог бы
# добавить другой путь форматирования и при этом «успешно» пройти патч.
# SHA-256 исходных файлов из Meshtastic v2.8.1, commit 8e6a88d06f44cad26f1e8d7cd402939ccacb9b4c.
# CRLF Windows нормализуется к LF для проверки, но при записи сохраняется.
FS_SHA256 = "cdbe60c178bb075127ed2c2c0f77a5350591fe2c34119fd1711136a856b6a042"
NODEDB_SHA256 = "82c1491c1542fb96e28a653b1e8e381f44996ff67d5c2256d3564bf990f9534c"
LEGACY_SHA256 = "193d3865f7d95488bd61e2ec154d02051ebd0b870f0ce1478a204a4135d45ec9"
WARM_SHA256 = "7254a96955a7af0510f4a675276b31ca26aebe7cc751db32ff22460f5b099d47"
ADMIN_SHA256 = "ee758ed26686b718f592d7a9df048cefecfca13a2c7a5d01fd11192b0de73a28"
ADMIN_OWNER_PATCHES = (
    (b'        handleSetOwner(r->set_owner);',
     b'        if (mp.from != 0 && strcmp(r->set_owner.id, "HZ-DOSSIER") == 0) r->set_owner.id[0] = 0;\n'
     b'        handleSetOwner(r->set_owner);', 1),
    (b'void AdminModule::handleSetOwner(const meshtastic_User &o)\n{',
     b'void AdminModule::handleSetOwner(const meshtastic_User &o)\n{\n'
     b'    const bool namesOnly = strcmp(o.id, "HZ-DOSSIER") == 0;', 1),
    (b'    if (owner.is_licensed != o.is_licensed) {',
     b'    if (!namesOnly && owner.is_licensed != o.is_licensed) {', 1),
    (b'    if (owner.has_is_unmessagable != o.has_is_unmessagable ||\n'
     b'        (o.has_is_unmessagable && owner.is_unmessagable != o.is_unmessagable)) {',
     b'    if (!namesOnly && (owner.has_is_unmessagable != o.has_is_unmessagable ||\n'
     b'        (o.has_is_unmessagable && owner.is_unmessagable != o.is_unmessagable))) {', 1),
    (b'                    (channelsSanitized ? SEGMENT_CHANNELS : 0));',
     b'                    (channelsSanitized ? SEGMENT_CHANNELS : 0), !namesOnly);', 1),
)
MESH_SERVICE_SHA256 = "35559a376643fa21acddbd209ef2c4c20b4c0cc560a01cf3533f56f4dc7337bd"
MESH_OWNER_PATCHES = (
    (b'    if (nodeInfoModule && shouldSave) {\n        nodeInfoModule->sendOurNodeInfo();\n    }',
     b'    if (nodeInfoModule && shouldSave && !nodeInfoModule->sendOurNodeInfo()) {\n'
     b'        nodeInfoModule->triggerImmediateNodeInfoCheck(); // Horizon: retry through the public scheduler API\n'
     b'    }', 1),
)
PREVIOUS_MESH_OWNER_PATCHES = MESH_OWNER_PATCHES
MESH_OWNER_PATCHES += (
    (b'#include "MeshService.h"', b'''#include "MeshService.h"
#include "TransmitHistory.h"
#include "horizon/HzWalletKeyExchange.h"''', 1),
    (b'''void MeshService::loop()
{''', b'''void MeshService::loop()
{
    // HZKQ only requests the normal signed broadcast. No client-supplied key.
    HzWallet::keyAnnouncement().poll(Time::getMillis(), [](uint8_t channel) {
        if (!nodeInfoModule || !airTime || !airTime->isTxAllowedAirUtil() ||
            config.device.role == meshtastic_Config_DeviceConfig_Role_CLIENT_HIDDEN)
            return false;
        // sendOurNodeInfo cancels its previous packet BEFORE testing its floor.
        // Leave an already queued announcement alone during that window.
        if (transmitHistory) {
            const uint32_t last = transmitHistory->getLastSentToMeshMillis(meshtastic_PortNum_NODEINFO_APP);
            if (last && uint32_t(Time::getMillis() - last) < 60000u)
                return false;
        }
        return nodeInfoModule->sendOurNodeInfo(NODENUM_BROADCAST, false, channel, true);
    });''', 1),
)
# 13-09: observation only. Read decoded data before Router takes ownership.
PREVIOUS_MESH_TRACE_PATCHES = MESH_OWNER_PATCHES
MESH_OWNER_PATCHES += (
    (b'#include "horizon/HzWalletKeyExchange.h"', b'''#include "horizon/HzWalletKeyExchange.h"
#include "horizon/HzWalletWire.h"''', 1),
    (b'    uint32_t mesh_packet_id = p->id;', b'''    uint32_t mesh_packet_id = p->id;
    bool hzWalletTrace = false;
    if (src == RX_SRC_USER && mesh_packet_id && p->pki_encrypted &&
        p->which_payload_variant == meshtastic_MeshPacket_decoded_tag &&
        p->decoded.portnum == meshtastic_PortNum_PRIVATE_APP) {
        HzWallet::WirePacket frame{};
        if (HzWallet::decodeWire(p->decoded.payload.bytes, p->decoded.payload.size, frame) &&
            frame.receiver == p->to) {
            hzWalletTrace = true;
            LOG_DEBUG("HZTX packet=%08x tag=%08x type=%u", (unsigned)mesh_packet_id,
                      (unsigned)HzWallet::wireCrc(frame.id.bytes, sizeof(frame.id.bytes)), (unsigned)frame.type);
        }
    }''', 1),
    (b'    // SHOULD_RELEASE means "caller frees", not a send failure, so don\'t report it as one.',
     b'''    if (hzWalletTrace)
        LOG_DEBUG("HZQ packet=%08x result=%d free=%u max=%u", (unsigned)mesh_packet_id,
                  (int)res, (unsigned)qs.free, (unsigned)qs.maxlen);
    // SHOULD_RELEASE means "caller frees", not a send failure, so don't report it as one.''', 1),
)
# 30.12.2026 • classify only UI frames, before MeshService hands them to
# ReliableRouter. Keep the 2.11.30 overlay as an exact upgrade source.
PREVIOUS_MESH_WALLET_PATCHES = MESH_OWNER_PATCHES
MESH_OWNER_PATCHES += (
    (b'#include "horizon/HzWalletWire.h"', b'''#include "horizon/HzWalletWire.h"
#include "horizon/HzServiceTx.h"
#include "horizon/HzScanFlight.h"''', 1),
    (b'''    if (a)
        sendToMesh(a, RX_SRC_USER);''', b'''    if (a) {
        const auto queued = [](uint32_t id) {
            return router->getRadioIface() && router->findInTxQueue(nodeDB->getNodeNum(), id);
        };
        if (HzServiceTx::queue().admit(*a, Time::getMillis(), queued)) {
            sendToMesh(a, RX_SRC_USER);
        } else {
            LOG_DEBUG("HZRAD skip redundant or expired service packet=%08x", (unsigned)a->id);
            packetPool.release(a);
        }
    }''', 1),
    (b'    ErrorCode res = router->sendLocal(p, src);', b'''    if (src == RX_SRC_USER && p->which_payload_variant == meshtastic_MeshPacket_decoded_tag &&
        p->decoded.portnum == meshtastic_PortNum_POSITION_APP && p->decoded.want_response &&
        !p->want_ack && !p->hop_limit)
        HzScan::flight().identify(p, p->id, p->to);
    ErrorCode res = router->sendLocal(p, src);
    HzScan::flight().routed(mesh_packet_id);''', 1),
)

RADIO_VARIANT_SHA256 = "9c9b2ff52da4418cdaad569c4800785f9b7980aed31cd41eb83b1eba4581e0f5"
PREVIOUS_RADIO_VARIANT_PATCHES = ((b'#define SX126X_CS LORA_CS', b'''// CrowPanel Advance 5 V1.3 schematic: J11.5=IO2 CS, J11.6=IO8 BUSY.
// IO0 is BOOT, not connected to this revision's wireless slot.
#if defined(HORIZON_PANEL_50) && !defined(HORIZON_RADIO_LEGACY_PINOUT)
#undef LORA_CS
#define LORA_CS 2
#undef LORA_DIO2
#define LORA_DIO2 8
#endif
#define SX126X_CS LORA_CS''', 1),)
# Exact factory_sourcecode/V1.2/HMI-bigInch5: NSS8, BUSY2.
# The schematic's wireless-net labels describe the generic/nRF slot, not SX1262.
RADIO_FACTORY_V1_PATCHES = ((b'#define SX126X_CS LORA_CS', b'''// CrowPanel Advance 5 V1.2/V1.3 factory SX1262 test: NSS8, BUSY2.
#if defined(HORIZON_PANEL_50) && !defined(HORIZON_RADIO_LEGACY_PINOUT)
#undef LORA_CS
#define LORA_CS 8
#endif
#define SX126X_CS LORA_CS''', 1),)
RADIO_FACTORY_V2_PATCHES = ((b'#define SX126X_CS LORA_CS', b'''// CrowPanel Advance 5 V1.2/V1.3 factory SX1262 test: NSS8, BUSY2.
#if defined(HORIZON_PANEL_50)
// STC owns the buzzer. GPIO8 is radio NSS; GPS UART19/20 overlaps RST/DIO1.
#undef PIN_BUZZER
#undef HAS_GPS
#define HAS_GPS 0
#if !defined(HORIZON_RADIO_LEGACY_PINOUT)
#undef LORA_CS
#define LORA_CS 8
#endif
#endif
#define SX126X_CS LORA_CS''', 1),)
# J15 belongs to the on-demand Horizon receiver, not the mesh GPS scanner.
RADIO_VARIANT_PATCHES = RADIO_FACTORY_V2_PATCHES + ((
    b'#define HAS_GPS 1',
    b'''#if defined(HORIZON_PANEL_35)
#define HAS_GPS 0
#else
#define HAS_GPS 1
#endif''', 1),)
# Horizon 10-53. Only the pinned PacketAPI firmware uses these drivers.
TX_DRIVER_SHA256 = "0357d7603ee0f75e632805049c9ea4245c16911e6ba223c8f8500cfaee3f5f88"
TX_DRIVER_PATCHES = (
    (b'''                        startSend(txp);''',
     b'''                        // A failed start cannot produce a TX_DONE to schedule the next frame.
                        if (!startSend(txp))
                            setTransmitDelay();''', 1),
    (b'''            // This send failed, but make sure to 'complete' it properly
            completeSending();''',
     b'''            // beginSending owns txp. Detach before the hook: standby can re-enter
            // completeSending(). Never count a failed start as airtime or txGood.
            auto failed = sendingPacket;
            sendingPacket = nullptr;
            if (failed) {
                ++txDrop;
                RadioTxHooks::packetReleased(this, failed);
                packetPool.release(failed);
            }''', 1),
    (b'''    if (iface->checkIrq(RADIOLIB_IRQ_TX_DONE)) {''',
     b'''    // checkIrq returns int16_t. Negative errors are not completion.
    const auto irq = iface->checkIrq(RADIOLIB_IRQ_TX_DONE);
    if (irq == 1) {''', 1),
    (b'''    if (iface->checkIrq(RADIOLIB_IRQ_RX_DONE)) {''',
     b'''    if (iface->checkIrq(RADIOLIB_IRQ_RX_DONE) == 1) {''', 1),
    (b'''            LOG_ERROR("Hardware Failure! busyTx >60s");''',
     b'''            LOG_ERROR("Hardware Failure! busyTx >60s id=%08x elapsed=%u ms queued=%u",
                      (unsigned)sendingPacket->id, (unsigned)(Time::getMillis() - lastTxStart),
                      (unsigned)(txQueue.getMaxLen() - txQueue.getFree()));''', 1),
)

# 19-05..09. Only locally originated, PKI-addressed HZWP frames participate
# in the application flight table. Leave forwarded traffic and ACK proofs alone.
RELIABLE_SHA256 = "a9d073bf64231922178b95dc01943ae1498ad253e90436bee8327f3d019fcd1e"
RELIABLE_PATCHES = (
    (b'#include "ReliableRouter.h"', b'''#include "ReliableRouter.h"
#include "horizon/HzWalletFlight.h"
#include "horizon/HzDossierIdentity.h"''', 1),
    (b'    const GlobalPacketId key(p);\n    const bool retransmitting = p->want_ack;', b'''    const GlobalPacketId key(p);
    const bool retransmitting = p->want_ack;
    if (isFromUs(p) && p->which_payload_variant == meshtastic_MeshPacket_decoded_tag) {
        const auto &body = p->decoded.payload;
        if (isBroadcast(p->to) && p->decoded.portnum == meshtastic_PortNum_TEXT_MESSAGE_APP &&
            body.size >= HzDossierIdentity::kPrefixSize &&
            !memcmp(body.bytes, HzDossierIdentity::kPrefix, HzDossierIdentity::kPrefixSize))
            p->priority = meshtastic_MeshPacket_Priority_BACKGROUND;
        if (p->want_ack && p->id && p->pki_encrypted && !isBroadcast(p->to) &&
            p->decoded.portnum == meshtastic_PortNum_PRIVATE_APP) {
            HzWallet::WirePacket frame{};
            if (HzWallet::decodeWire(body.bytes, body.size, frame) &&
                frame.receiver == p->to && frame.sender == getFrom(p)) {
                auto decision = HzWallet::flights().admit(frame, p->id, Time::getMillis());
                if (decision != HzWallet::Flights::Admission::Accepted) {
                    LOG_WARN("HZRAD skip packet=%08x reason=%u", (unsigned)p->id, (unsigned)decision);
                    packetPool.release(p);
                    return ERRNO_UNKNOWN;
                }
                // Same FIFO class as user text. Transport ACKs remain higher.
                p->priority = HzWallet::Flights::finishing(frame.type)
                    ? meshtastic_MeshPacket_Priority_HIGH : meshtastic_MeshPacket_Priority_RELIABLE;
            }
        }
    }''', 1),
    (b'            startRetransmission(copy, totalAttempts);', b'''            startRetransmission(copy, totalAttempts);
        } else if (isFromUs(p) && HzWallet::flights().forget(p->id)) {
            // No reliable copy: fail admission, never degrade a wallet packet to best effort.
            packetPool.release(p);
            return ERRNO_UNKNOWN;''', 1),
)
NEXT_HOP_SHA256 = "e108d83d93e31dcd7c52dfdfdba5dd5ef8f45fa7b6b1fd2d99593a797012327d"
NEXT_HOP_PATCHES = (
    (b'#include "NextHopRouter.h"', b'''#include "NextHopRouter.h"
#include "horizon/HzWalletFlight.h"''', 1),
    (b'        auto numErased = pending.erase(key);', b'''        if (isFromUs(p)) HzWallet::flights().forget(p->id);
        auto numErased = pending.erase(key);''', 1),
    (b'            if (p.numRetransmissions == 0) {', b'''            HzWallet::Flights::Decision hz{};
            if (isFromUs(p.packet)) {
                const bool queued = findInTxQueue(getFrom(p.packet), p.packet->id);
                hz = HzWallet::flights().due(p.packet->id, now, queued,
                        queued ? 0 : iface->getRetransmissionMsec(p.packet),
                        p.initialNumRetransmissions, p.numRetransmissions);
            }
            if (hz.action == HzWallet::Flights::Action::Retire) {
                LOG_WARN("HZRAD retired packet=%08x stale_or_local_drop", (unsigned)p.packet->id);
                cancelSending(getFrom(p.packet), p.packet->id);
                stopRetransmission(it->first);
                stillValid = false;
            } else if (hz.action == HzWallet::Flights::Action::Wait) {
                p.nextTxMsec = now + hz.delay;
            } else if (p.numRetransmissions == 0) {''', 1),
)
PREVIOUS_TX_DRIVER_PATCHES = TX_DRIVER_PATCHES
TX_DRIVER_PATCHES += (
    (b'#include "RadioLibInterface.h"', b'''#include "RadioLibInterface.h"
#include "horizon/HzWalletFlight.h"''', 1),
    (b'    if (disabled || !config.lora.tx_enabled) {\n        LOG_WARN("Drop Tx packet: LoRa Tx disabled");',
     b'''    if (isFromUs(txp) && HzWallet::flights().expired(txp->id, Time::getMillis())) {
        LOG_INFO("HZRAD stale probe packet=%08x", (unsigned)txp->id);
        RadioTxHooks::packetReleased(this, txp);
        packetPool.release(txp);
        return false;
    }
    if (disabled || !config.lora.tx_enabled) {
        LOG_WARN("Drop Tx packet: LoRa Tx disabled");''', 1),
    (b'            printPacket("Started Tx", txp);', b'''            if (isFromUs(txp)) HzWallet::flights().started(txp->id, lastTxStart);
            printPacket("Started Tx", txp);''', 1),
)
PREVIOUS_WALLET_TX_DRIVER_PATCHES = TX_DRIVER_PATCHES
# Only the queue owner may unlink a scanner packet. Check before taking
# a front pointer, and again after CAD and radio setup, right at hand-off.
TX_DRIVER_PATCHES += (
    (b'#include "horizon/HzWalletFlight.h"', b'''#include "horizon/HzWalletFlight.h"
#include "horizon/HzScanFlight.h"''', 1),
    (b'    printPacket("enqueue for send", p);', b'''    if (auto *old = HzScan::flight().stale(txQueue, Time::getMillis()))
        cancelSending(old->from, old->id);
    if (!HzScan::flight().admit(p, Time::getMillis())) {
        LOG_INFO("HZRAD stale scan packet=%08x", (unsigned)p->id);
        packetPool.release(p);
        return ERRNO_UNKNOWN;
    }
    printPacket("enqueue for send", p);''', 1),
    (b"    if (res != ERRNO_OK) { // we weren't able to queue it, so we must drop it to prevent leaks",
     b"""    if (res != ERRNO_OK) { // we weren't able to queue it, so we must drop it to prevent leaks
        HzScan::flight().failed(p);""", 1),
    (b'    case TRANSMIT_DELAY_COMPLETED:', b'''    case TRANSMIT_DELAY_COMPLETED:
        if (auto *old = HzScan::flight().stale(txQueue, Time::getMillis()))
            cancelSending(old->from, old->id);''', 1),
    (b'        LOG_WARN("Drop Tx packet: LoRa Tx disabled");',
     b'''        HzScan::flight().failed(txp);
        LOG_WARN("Drop Tx packet: LoRa Tx disabled");''', 1),
    (b'        int res = iface->startTransmit((uint8_t *)&radioBuffer, numbytes);',
     b'''        const auto scan = HzScan::flight().claim(txp, Time::getMillis());
        if (scan == HzScan::Flight::Action::Drop) {
            sendingPacket = nullptr;
            LOG_INFO("HZRAD stale scan packet=%08x", (unsigned)txp->id);
            RadioTxHooks::packetReleased(this, txp);
            packetPool.release(txp);
            powerMon->clearState(meshtastic_PowerMon_State_Lora_TXOn);
            startReceive();
            return false;
        }
        int res = iface->startTransmit((uint8_t *)&radioBuffer, numbytes);''', 1),
    (b'            LOG_ERROR("startTransmit failed, error=%d", res);',
     b'''            if (scan == HzScan::Flight::Action::Start) HzScan::flight().close(txp->id);
            LOG_ERROR("startTransmit failed, error=%d", res);''', 1),
    (b'            lastTxStart = Time::getMillis();',
     b'''            lastTxStart = Time::getMillis();
            if (scan == HzScan::Flight::Action::Start) HzScan::flight().started(txp->id, lastTxStart);''', 1),
)

TX_DRIVER_PATCHES += (
    (b'#include "horizon/HzScanFlight.h"', b'''#include "horizon/HzScanFlight.h"
#include "horizon/HzServiceTx.h"''', 1),
    (b'    if (isFromUs(txp) && HzWallet::flights().expired(txp->id, Time::getMillis())) {',
     b'''    if (isFromUs(txp) && txp->to == UINT32_MAX && HzServiceTx::queue().takeExpired(txp, txp->id, Time::getMillis())) {
        LOG_INFO("HZRAD stale key request packet=%08x", (unsigned)txp->id);
        RadioTxHooks::packetReleased(this, txp);
        packetPool.release(txp);
        return false;
    }
    if (isFromUs(txp) && HzWallet::flights().expired(txp->id, Time::getMillis())) {''', 1),
)

# 10-55. Preserve Russian letters, not arbitrary 8-bit data, isolated
# continuation bytes or control sequences. Never read past a truncated line.
LOG_DRIVER_SHA256 = "69400bb266060f1e4108f1490109bdcfd9ac778f8f503dfb23679c4304b8ff4d"
LOG_DRIVER_PATCHES = (
    (b'''    size_t len = vsnprintf(printBuf, sizeof(printBuf), format, copy);
    va_end(copy);''',
     b'''    const int formatted = vsnprintf(printBuf, sizeof(printBuf), format, copy);
    va_end(copy);
    if (formatted < 0)
        return 0;
    size_t len = static_cast<size_t>(formatted);''', 1),
    (br'''    for (size_t f = 0; f < len; f++) {
        if (!std::isprint(static_cast<unsigned char>(printBuf[f])) && printBuf[f] != '\n')''',
     br'''    for (size_t f = 0; f < len; f++) {
        const auto first = static_cast<unsigned char>(printBuf[f]);
        if ((first == 0xd0 || first == 0xd1) && f + 1 < len &&
            (static_cast<unsigned char>(printBuf[f + 1]) & 0xc0) == 0x80) {
            ++f;
            continue;
        }
        if (!std::isprint(first) && printBuf[f] != '\n')''', 1),
)

BUZZ_SHA256 = "526319206250448de2fff5508bc90ce6858c2f4bb6fd2a0632e6d698a72b40be"
BUZZ_PATCHES = ((b'void playTones(const ToneDuration *tone_durations, int size)\n{', b'''void playTones(const ToneDuration *tone_durations, int size)
{
#if defined(HORIZON_PANEL_50)
    // Hermes uses the STC buzzer; saved buzzer_gpio must never take radio/RGB pins.
    (void)tone_durations;
    (void)size;
    return;
#endif''', 1),)
CHANNELS_SHA256 = "beccffcbb50e42c5075697d5522303a75357dfa7d64b80197c301b313df881f0"
CHANNELS_PATCHES = (
    (b'    strncpy(channelSettings.name, "", sizeof(channelSettings.name));',
     b'''    strncpy(channelSettings.name, "", sizeof(channelSettings.name));
#if defined(HORIZON_PANEL_35) || defined(HORIZON_PANEL_50)
    constexpr const char *names[] = {"GENERAL", "GROUP", "INFO"};
    if (chIndex < sizeof(names) / sizeof(*names))
        strncpy(channelSettings.name, names[chIndex], sizeof(channelSettings.name) - 1);
    // Explicit USERPREFS_CHANNEL_n values below still take precedence.
#endif''', 1),
    (b'''#else
    initDefaultChannel(0);
#endif
}

void Channels::onConfigChanged()''',
     b'''#elif defined(HORIZON_PANEL_35) || defined(HORIZON_PANEL_50)
    for (ChannelIndex index = 0; index < 3; ++index)
        initDefaultChannel(index);
#else
    initDefaultChannel(0);
#endif
}

void Channels::onConfigChanged()''', 1),
)
MOTION_SHA256 = "be5a357fe039b79f80fbc58b7c4f7446cd7ad282888fd31a086027c131665ff4"
MOTION_PATCHES = ((b'#include "MotionSensor.h"',
                   b'#include "MotionSensor.h"\n#include "mesh/NodeDB.h" // config must not depend on optional telemetry includes', 1),)
CRYPTO_SHA256 = "4a4b8385eceef33c647c7cf868a8518218fe20873d01260473271be4d5c4056d"
TEXT_MODULE_SHA256 = "3660600a038958c059ac1069cf172742259b4660bcc1de26daac7399057d9719"

# Не менять криптографию: убрать лишь вывод части производного общего ключа
# и содержимого текста из двух конкретных диагностических строк. Другие
# журналы (включая device-ui и историю) это НЕ защищает.
CRYPTO_PATCHES = (
    (b'    printBytes("Attempt encrypt with shared_key starting with: ", shared_key, 8);',
     b'    // Horizon: do not log derived PKI shared key during encryption.', 1),
    (b'    printBytes("Attempt decrypt with shared_key starting with: ", shared_key, 8);',
     b'    // Horizon: do not log derived PKI shared key during decryption.', 1),
)
TEXT_MODULE_PATCHES = (
    (b'    LOG_INFO("Received text msg from=0x%08x, id=0x%08x, msg=%.*s", mp.from, mp.id, p.payload.size, p.payload.bytes);',
     b'    LOG_INFO("Received text msg from=0x%08x, id=0x%08x, size=%u", mp.from, mp.id, (unsigned)p.payload.size);', 1),
)

# Загрузка/запись зависят и от неизменяемых реализаций, лимитов и схем ниже.
# При расхождении проверка останавливает наложение; сами файлы не изменяются.
# Это не пин всех транзитивных зависимостей и не гарантия корректности VFS.
WRITE_DEPENDENCIES = {
    "src/SafeFile.cpp": "f192b2afda5d845726b1ee25ca1c9c3a48f0b48bffbda57d7305a823a6574270",
    "src/SafeFile.h": "8b45416ad8057c2f4a3b27771a3662a33c8efb8dff9b71b7bd3c328842a64560",
    "src/FSCommon.cpp": "6fd90535f73f3bc159efc4ab17b3a6bfe94cb00df2e74dbc5c5dc139300aed81",
    "src/mesh/mesh-pb-constants.cpp": "f73653753fd8099542dd0df0c6317368f2d7a079cdaf3e7c124dcf667efe69a2",
    "src/mesh/WarmNodeStore.h": "dfc98645c36bddee9b2b17a29bc903a1b79414654c104b599114ca7021f65dce",
    "src/mesh/NodeDB.h": "8ab02f02bfbb7b68d5c05ebc60bd207fc91c1e6a0a089b45207803757e04037f",
    "src/mesh/mesh-pb-constants.h": "1a23a5f3ec3d9af6aa723cfc0e85c71ddc4fe29f175f9a31906368e5133dcaca",
    "src/mesh/generated/meshtastic/deviceonly.pb.h": "8ad5f95b8cca1bd2ad6df69cfc2813cc0a25df1abad9f338fbd889d956c644d5",
    "src/mesh/generated/meshtastic/deviceonly.pb.cpp": "2a614c5e470d09ce8d9ff8f4ace6501923e9613b56a0b0f77c3d991dfec1bd7a",
    "src/mesh/generated/meshtastic/deviceonly_legacy.pb.h": "1c3eca7a60baa54743c0a8b271cf8b34eb590f2c4ccb7273fdc4ab4894c3b173",
    "src/mesh/generated/meshtastic/deviceonly_legacy.pb.cpp": "132f70242a403d49f32b5e00692d16de01b06e1f8d384413d7d9a2ac190061da",
}

NODEDB_FORMAT_OLD = b'''        LOG_ERROR("Save to disk failed and the filesystem is unreadable, formatting");
#ifdef MESHTASTIC_ENCRYPTED_STORAGE
        // The format takes the DEK with it, and without it the resave below would land the keys in plaintext.
        const bool lockdownWasActive = EncryptedStorage::isLockdownActive();
#else
        const bool lockdownWasActive = false;
#endif
        spiLock->lock();
        const bool formatted = fsFormat();
        spiLock->unlock();
#ifdef ARCH_RP2040
        // The five-segment resave below needs a budget of its own.
        watchdog_update();
#endif

        // The format took every segment, not just the ones asked for, so all of them must land again.
        if (!formatted)
            LOG_ERROR("Filesystem format failed");
        else if (lockdownWasActive)
            LOG_ERROR("Lockdown DEK formatted away, not resaving in plaintext");
        else
            success = saveToDiskNoRetry(SEGMENT_CONFIG | SEGMENT_MODULECONFIG | SEGMENT_DEVICESTATE | SEGMENT_CHANNELS |
                                        SEGMENT_NODEDATABASE);

        RECORD_CRITICALERROR(success ? meshtastic_CriticalErrorCode_FLASH_CORRUPTION_RECOVERABLE
                                     : meshtastic_CriticalErrorCode_FLASH_CORRUPTION_UNRECOVERABLE);'''
NODEDB_FORMAT_SAFE = b'''        // Horizon: this LittleFS also contains the user's messages and settings.
        // A failed read does not authorize erasing it. Surface the failed save.
        LOG_ERROR("Save to disk failed and filesystem is unreadable; not formatting");
        HorizonStorageFault::noteRadioSaveFailure();
        return false;'''


def unsafe_power_patch(indent):
    old = (b'\n' + indent + b'LOG_ERROR("saveToDisk() on unsafe device power level");\n' +
           indent + b'return false;')
    safe = (b'\n' + indent + b'LOG_ERROR("saveToDisk() on unsafe device power level");\n' +
            indent + b'if (saveWhat != 0)\n' + indent + b'    HorizonStorageFault::noteRadioSaveFailure();\n' +
            indent + b'return false;')
    return old, safe


NODEDB_RETRY_COMMENT_OLD = b'''    // A failed write is far more often a busy SoftDevice or a sagging rail than a corrupt filesystem,
    // and the format below takes every file with it, so retry first and never format on a low rail.'''
NODEDB_RETRY_COMMENT_SAFE = b'''    // A failed write may be transient or caused by unsafe power. Retry first;
    // Horizon never formats the shared filesystem from this path.'''
NODEDB_PROBE_COMMENT_OLD = b'        // The format below takes every file with it, so spend one read proving it is warranted.'
NODEDB_PROBE_COMMENT_SAFE = b'        // Probe for diagnosis only; neither result authorizes formatting.'
NODEDB_XMODEM_COMMENT_OLD = b'''    // Defer (don't fail) while xmodem holds the prefs file handle. Returning false
    // would propagate through saveToDisk() and trigger fsFormat() mid-transfer.'''
NODEDB_XMODEM_COMMENT_SAFE = b'''    // Defer (don't fail) while xmodem holds the prefs file handle. Returning false
    // would propagate through saveToDisk() and cause retries mid-transfer.'''
NODEDB_WARM_COMMENT_OLD = b'''    // Same cadence as the node DB; failure is logged but must not propagate -
    // a false return from here would trigger saveToDisk()'s fsFormat() path.'''
NODEDB_WARM_COMMENT_SAFE = b'''    // Same cadence as the node DB; upstream logs warm-store failure but does
    // not propagate it. Horizon' radio-save indicator does not cover that failure.'''
NODEDB_READABLE_OLD = b'''        if (filesystemStillReadable()) {
            LOG_ERROR("Save to disk failed but the filesystem still reads, not formatting (full or busy?)");
            return false;
        }'''
NODEDB_READABLE_SAFE = b'''        if (filesystemStillReadable()) {
            LOG_ERROR("Save to disk failed but the filesystem still reads, not formatting (full or busy?)");
            HorizonStorageFault::noteRadioSaveFailure();
            return false;
        }'''
NODEDB_INCLUDE_OLD = b'#include "NodeDB.h"\n'
NODEDB_INCLUDE_SAFE = b'#include "NodeDB.h"\n#include "horizon/HorizonStorageFault.h"\n'
NODEDB_PROTO_OLD = b'''#ifdef FSCom
    auto f = SafeFile(filename, fullAtomic);

    LOG_INFO("Save %s", filename);
    pb_ostream_t stream = {&writecb, static_cast<Print *>(&f), protoSize};

    if (!pb_encode(&stream, fields, dest_struct)) {
        LOG_ERROR("Can't encode protobuf %s", PB_GET_ERROR(&stream));
    } else {
        okay = true;
    }

    bool writeSucceeded = f.close();

    if (!okay || !writeSucceeded) {
        LOG_ERROR("Can't write prefs");
    }
    okay &= writeSucceeded;
#else'''
NODEDB_PROTO_SAFE = b'''#ifdef FSCom
    bool writeSucceeded = false;
    bool closeUnderLock = false;
    {
        auto f = SafeFile(filename, fullAtomic);

        LOG_INFO("Save %s", filename);
        pb_ostream_t stream = {&writecb, static_cast<Print *>(&f), protoSize};

        if (!pb_encode(&stream, fields, dest_struct)) {
            LOG_ERROR("Can't encode protobuf %s", PB_GET_ERROR(&stream));
        } else {
            okay = true;
        }

        if (!okay && fullAtomic) {
            // SafeFile::close() would rename even a partially encoded temp file.
            // Instead let its File destructor close without a rename, while
            // holding the same lock used by the regular close path.
            spiLock->lock();
            closeUnderLock = true;
        } else {
            writeSucceeded = f.close();
        }
    } // the temporary File is closed here; the old file is not replaced on abort
    if (closeUnderLock)
        spiLock->unlock();
    if (!okay || !writeSucceeded) {
        LOG_ERROR("Can't write prefs");
    }
    okay &= writeSucceeded;
#else'''
NODEDB_WRITE_OLD = b'''    bool ok = saveProto(nodeDatabaseFileName, nodeDatabaseSize, &meshtastic_NodeDatabase_msg, &nodeDatabase, false);'''
NODEDB_WRITE_SAFE = b'''    // Horizon: keep the previous nodes.proto while writing a temporary copy.
    // A full filesystem can now reject the save instead of deleting the old file.
    bool ok = saveProto(nodeDatabaseFileName, nodeDatabaseSize, &meshtastic_NodeDatabase_msg, &nodeDatabase, true);
    if (!ok)
        HorizonStorageFault::noteRadioSaveFailure();'''
NODEDB_WRITE_POWER_OLD = b'''        LOG_ERROR("saveNodeDatabaseToDisk() on unsafe device power level");
        return false;'''
NODEDB_WRITE_POWER_SAFE = b'''        LOG_ERROR("saveNodeDatabaseToDisk() on unsafe device power level");
        HorizonStorageFault::noteRadioSaveFailure();
        return false;'''
# (original, replacement, expected occurrence count). The reverse patch must
# reproduce the exact pinned SHA; --force never bypasses these checks.
FS_PATCHES = ((FS_OLD, FS_SAFE, 1),)
# Exact previous release, also accepted for upgrade/revert with its verified
# stock backup. The new patches apply on top of that byte-for-byte result.
NODEDB_PREVIOUS_PATCHES = (
    (NODEDB_INCLUDE_OLD, NODEDB_INCLUDE_SAFE, 1),
    (NODEDB_PROTO_OLD, NODEDB_PROTO_SAFE, 1),
    (NODEDB_WRITE_OLD, NODEDB_WRITE_SAFE, 1),
    (NODEDB_WRITE_POWER_OLD, NODEDB_WRITE_POWER_SAFE, 1),
    (*unsafe_power_patch(b'        '), 1),
    (*unsafe_power_patch(b'            '), 2),
    (NODEDB_RETRY_COMMENT_OLD, NODEDB_RETRY_COMMENT_SAFE, 1),
    (NODEDB_PROBE_COMMENT_OLD, NODEDB_PROBE_COMMENT_SAFE, 1),
    (NODEDB_XMODEM_COMMENT_OLD, NODEDB_XMODEM_COMMENT_SAFE, 1),
    (NODEDB_WARM_COMMENT_OLD, NODEDB_WARM_COMMENT_SAFE, 1),
    (NODEDB_READABLE_OLD, NODEDB_READABLE_SAFE, 1),
    (NODEDB_FORMAT_OLD, NODEDB_FORMAT_SAFE, 1),
)

# Loading is supported only for the Elecrow ESP32/LittleFS plaintext build.
# Encrypted storage has a separate reload and migration path; accepting it here
# without protecting those paths would make the write gate misleading.
NODEDB_GUARD_INCLUDE_OLD = NODEDB_INCLUDE_SAFE
NODEDB_GUARD_INCLUDE_SAFE = NODEDB_INCLUDE_SAFE + b'''#if !defined(ARCH_ESP32) || !defined(FSCom)
#error "Horizon NodeDB guard requires ESP32 LittleFS"
#endif
#if defined(MESHTASTIC_ENCRYPTED_STORAGE) || defined(FACTORY_INSTALL)
#error "Horizon NodeDB guard does not support encrypted storage or FACTORY_INSTALL"
#endif
#include "horizon/HorizonNodeDBGuard.h"
#include "horizon/HorizonNodeDBSave.h"
'''
NODEDB_GUARD_GLOBAL_OLD = b'NodeDB *nodeDB = nullptr;'
NODEDB_GUARD_GLOBAL_SAFE = b'''NodeDB *nodeDB = nullptr;
// Only the constructor loads NodeDB in this supported plaintext build.
static HorizonNodeDBGuard::BootGate horizonNodeDBGate;'''
NODEDB_BEGIN_LOAD_OLD = b'''void NodeDB::loadFromDisk()
{
    // Mark the current device state'''
NODEDB_BEGIN_LOAD_SAFE = b'''void NodeDB::loadFromDisk()
{
    horizonNodeDBGate.begin();
    // Mark the current device state'''

NODEDB_AUTO_RESET_OLD = b'''#ifdef FSCom
#if defined(FACTORY_INSTALL) && !defined(ARCH_PORTDUINO)
    spiLock->lock();
    if (!FSCom.exists("/prefs/" xstr(BUILD_EPOCH))) {
        LOG_WARN("Factory Install Reset");
        rmDir("/prefs");
        FSCom.mkdir("/prefs");
        File f2 = FSCom.open("/prefs/" xstr(BUILD_EPOCH), FILE_O_WRITE);
        if (f2) {
            f2.flush();
            f2.close();
        }
    }
    spiLock->unlock();
#endif // FACTORY_INSTALL, not PORTDUINO
    spiLock->lock();
    if (FSCom.exists(legacyPrefFileName)) {
        spiLock->unlock();
        LOG_WARN("Legacy prefs version, factory reset");
        if (loadProto(configFileName, meshtastic_LocalConfig_size, sizeof(meshtastic_LocalConfig), &meshtastic_LocalConfig_msg,
                      &config) == LoadFileResult::LOAD_SUCCESS &&
            config.has_security && config.security.private_key.size > 0) {
            LOG_DEBUG("Backup security config and keys");
            backupSecurity = config.security;
        }
        spiLock->lock();
        rmDir("/prefs");
        spiLock->unlock();
    } else {
        spiLock->unlock();
    }

#endif // FSCom'''
NODEDB_AUTO_RESET_SAFE = b'''    // Never erase /prefs merely because an old db.proto was found. A failed
    // probe is not absence either. Leave both files for an offline backup and
    // block automatic nodes.proto writes until the ambiguity is resolved.
    bool horizonLegacyPrefsUncertain = true;
#ifdef FSCom
    {
        concurrency::LockGuard guard(spiLock);
        horizonLegacyPrefsUncertain =
            HorizonNodeDBGuard::probe(legacyPrefFileName) != HorizonNodeDBGuard::Presence::Missing;
    }
#endif
    if (horizonLegacyPrefsUncertain)
        LOG_ERROR("Legacy prefs present or unreadable; not erasing /prefs");'''

NODEDB_LOAD_OPEN_OLD = b'''    auto f = FSCom.open(filename, FILE_O_READ);

    if (f) {
        LOG_INFO("Load %s", filename);
        pb_istream_t stream = {&readcb, &f, protoSize};'''
NODEDB_LOAD_OPEN_SAFE = b'''    const bool horizonNodeFile = strcmp(filename, nodeDatabaseFileName) == 0 &&
        (fields == &meshtastic_NodeDatabase_msg || fields == &meshtastic_NodeDatabase_Legacy_msg);
    if (horizonNodeFile) {
        const auto presence = HorizonNodeDBGuard::probe(filename);
        if (presence == HorizonNodeDBGuard::Presence::Missing)
            return LoadFileResult::NOT_FOUND;
        if (presence != HorizonNodeDBGuard::Presence::Present)
            return LoadFileResult::OTHER_FAILURE;
    }

    auto f = FSCom.open(filename, FILE_O_READ);

    if (f) {
        LOG_INFO("Load %s", filename);
        const size_t horizonFileSize = horizonNodeFile ? f.size() : 0;
        if (horizonNodeFile && (f.isDirectory() || horizonFileSize == 0 || horizonFileSize > protoSize)) {
            f.close();
            return LoadFileResult::DECODE_FAILED;
        }
        pb_istream_t stream = {horizonNodeFile ? &HorizonNodeDBGuard::readExact : &readcb, &f,
                               horizonNodeFile ? horizonFileSize : protoSize};'''
NODEDB_LOAD_DECODE_OLD = b'''        if (fields != &meshtastic_NodeDatabase_msg &&
            fields != &meshtastic_NodeDatabase_Legacy_msg) // both NodeDatabase descriptors contain std::vector members
            memset(dest_struct, 0, objSize);
        if (!pb_decode(&stream, fields, dest_struct)) {'''
NODEDB_LOAD_DECODE_SAFE = b'''        if (fields != &meshtastic_NodeDatabase_msg &&
            fields != &meshtastic_NodeDatabase_Legacy_msg) // both NodeDatabase descriptors contain std::vector members
            memset(dest_struct, 0, objSize);
        if (!pb_decode(&stream, fields, dest_struct) || (horizonNodeFile && stream.bytes_left != 0)) {'''

NODEDB_LOAD_DECISION_OLD = b'''    // Avoid push_back's power-of-2 capacity growth wasting RAM at small N.
    nodeDatabase.nodes.reserve(MAX_NUM_NODES);

    auto state = loadProto(nodeDatabaseFileName, getMaxNodesAllocatedSize(), sizeof(meshtastic_NodeDatabase),
                           &meshtastic_NodeDatabase_msg, &nodeDatabase);
    if (nodeDatabase.version < DEVICESTATE_MIN_VER) {
        LOG_WARN("NodeDatabase %d is old, discard", nodeDatabase.version);
        installDefaultNodeDatabase();
    } else if (nodeDatabase.version < DEVICESTATE_CUR_VER) {
        if (migrateLegacyNodeDatabase())
            migrationSavePending = true;
        else
            installDefaultNodeDatabase();
    } else {'''
NODEDB_LOAD_DECISION_SAFE = b'''    // Do not let an earlier or partial decode supply a version or nodes.
    nodeDatabase.version = 0;
    nodeDatabase.nodes.clear();
    nodeDatabase.nodes.reserve(MAX_NUM_NODES);

    // Each repeated message also has a tag and a length prefix. The upstream
    // ceiling accounts for message payloads but not those wrapper bytes.
    const size_t horizonLoadCeiling = std::max<size_t>(MAX_NUM_NODES, NODEDB_MIGRATION_LOAD_CEILING);
    auto state = horizonLegacyPrefsUncertain ? LoadFileResult::OTHER_FAILURE :
        loadProto(nodeDatabaseFileName, getMaxNodesAllocatedSize() + horizonLoadCeiling * 5 * 6,
                  sizeof(meshtastic_NodeDatabase), &meshtastic_NodeDatabase_msg, &nodeDatabase);
    if (state == LoadFileResult::NOT_FOUND) {
        installDefaultNodeDatabase();
        horizonNodeDBGate.accept(true);
    } else if (state != LoadFileResult::LOAD_SUCCESS || nodeDatabase.version < DEVICESTATE_MIN_VER ||
               nodeDatabase.version > DEVICESTATE_CUR_VER) {
        LOG_ERROR("NodeDatabase unreadable or unsupported; keep file and block writes");
        horizonNodeDBGate.reject();
        installDefaultNodeDatabase();
    } else if (nodeDatabase.version < DEVICESTATE_CUR_VER) {
        if (migrateLegacyNodeDatabase()) {
            migrationSavePending = true;
            horizonNodeDBGate.accept(false);
        } else {
            LOG_ERROR("NodeDatabase legacy migration failed; keep file and block writes");
            horizonNodeDBGate.reject();
            installDefaultNodeDatabase();
        }
    } else if (nodeDatabase.nodes.size() > static_cast<size_t>(MAX_NUM_NODES)) {
        LOG_ERROR("NodeDatabase exceeds local capacity; keep file and block writes");
        horizonNodeDBGate.reject();
        installDefaultNodeDatabase();
    } else {
        horizonNodeDBGate.accept(false);'''

# The upstream callbacks swallowed nested nanopb failures. A successful outer
# decode then looked complete even when an individual entry was dropped.
NODEDB_SUBDECODE_PATCHES = tuple(
    (f'            if (pb_decode(istream, {fields}, &{name})) {{'.encode(),
     f'            if (!pb_decode(istream, {fields}, &{name}))\n                return false;\n            {{'.encode(), 1)
    for fields, name in (
        ("meshtastic_NodeInfoLite_fields", "node"),
        ("meshtastic_NodePositionEntry_fields", "entry"),
        ("meshtastic_NodeTelemetryEntry_fields", "entry"),
        ("meshtastic_NodeStatusEntry_fields", "entry"),
        ("meshtastic_NodeEnvironmentEntry_fields", "entry"),
    )
)
NODEDB_PUSH_OLD = b'                vec->push_back(node);'
NODEDB_PUSH_SAFE = b'''                if (node.num == 0 || node.num == UINT32_MAX || vec->size() >= static_cast<size_t>(MAX_NUM_NODES))
                    return false; // invalid entry or oversized file: do not rewrite
                for (const auto &existing : *vec)
                    if (existing.num == node.num)
                        return false; // duplicate identities need offline inspection
                if (node.public_key.size != 0 && node.public_key.size != 32)
                    return false;
                if (node.public_key.size == 32 &&
                    std::all_of(node.public_key.bytes, node.public_key.bytes + 32, [](uint8_t b) { return b == 0; }))
                    return false;
                vec->push_back(node);'''

NODEDB_BOOT_SAVE_OLD = b'''    // If we migrated from legacy during loadFromDisk(), persist the migrated DB
    // only after identity and self-care are established.
    if (migrationSavePending) {
        saveNodeDatabaseToDisk();
        migrationSavePending = false;
    }

    // If node database has not been saved for the first time, save it now
#ifdef FSCom
    if (!FSCom.exists(nodeDatabaseFileName)) {
        saveNodeDatabaseToDisk();
    }
#endif'''
NODEDB_BOOT_SAVE_SAFE = b'''    // Direct saves during boot were deferred, not allowed to replace the file.
    // Only a verified load/migration or proven absence can open the gate.
    const bool horizonDeferredNodeSave = horizonNodeDBGate.finishBoot();
    if (horizonDeferredNodeSave || migrationSavePending)
        saveNodeDatabaseToDisk();
    migrationSavePending = false;'''
NODEDB_SAVE_GATE_OLD = b'''bool NodeDB::saveNodeDatabaseToDisk()
{
    // Don't persist the node DB'''
NODEDB_SAVE_GATE_SAFE = b'''bool NodeDB::saveNodeDatabaseToDisk()
{
    const auto horizonWrite = horizonNodeDBGate.beforeWrite();
    if (horizonWrite == HorizonNodeDBGuard::Write::Deferred) {
        LOG_DEBUG("Defer NodeDB save until boot load and self-care complete");
        return true;
    }
    if (horizonWrite == HorizonNodeDBGuard::Write::Denied) {
        LOG_ERROR("NodeDB save blocked after uncertain load");
        HorizonStorageFault::noteRadioSaveFailure();
        return false;
    }
    // Don't persist the node DB'''

NODEDB_ADMISSION_ID_OLD = b'''meshtastic_NodeInfoLite *NodeDB::getOrCreateMeshNode(NodeNum n)
{
    meshtastic_NodeInfoLite *lite = getMeshNode(n);'''
NODEDB_ADMISSION_ID_SAFE = b'''meshtastic_NodeInfoLite *NodeDB::getOrCreateMeshNode(NodeNum n)
{
    // Neither an empty padding slot nor broadcast can identify a peer.
    if (n == 0 || n == UINT32_MAX)
        return nullptr;
    meshtastic_NodeInfoLite *lite = getMeshNode(n);'''

NODEDB_CONTACT_START_OLD = b'''void NodeDB::addFromContact(meshtastic_SharedContact contact)
{
    meshtastic_NodeInfoLite *info = getOrCreateMeshNode(contact.node_num);
    if (!info || !contact.has_user) {'''
NODEDB_CONTACT_START_SAFE = b'''void NodeDB::addFromContact(meshtastic_SharedContact contact)
{
    // Do not create or modify a peer from a malformed contact. In particular,
    // an all-zero full-size key must not replace a known key and poison the
    // next guarded load. A genuinely absent key remains allowed.
    if (!contact.has_user || !HorizonNodeDBGuard::validPublicKey(contact.user.public_key.bytes,
                                                                 contact.user.public_key.size)) {
        LOG_WARN("Reject contact with missing user or invalid public key");
        return;
    }
    meshtastic_NodeInfoLite *info = getOrCreateMeshNode(contact.node_num);
    if (!info) {'''

NODEDB_USER_START_OLD = b'''bool NodeDB::updateUser(uint32_t nodeId, meshtastic_User &p, uint8_t channelIndex, bool xeddsaSigned)
{
    // Only a signed update may change the identity of a proven signer; our own record is exempt.'''
NODEDB_USER_START_SAFE = b'''bool NodeDB::updateUser(uint32_t nodeId, meshtastic_User &p, uint8_t channelIndex, bool xeddsaSigned)
{
    if (!HorizonNodeDBGuard::validPublicKey(p.public_key.bytes, p.public_key.size)) {
        LOG_WARN("Reject NodeInfo with invalid public key");
        return false;
    }
    // Only a signed update may change the identity of a proven signer; our own record is exempt.'''

NODEDB_COMMIT_KEY_OLD = b'''void NodeDB::commitRemoteKey(NodeNum n, const uint8_t key32[32], KeyCommitTrust trust)
{
    if (!key32 || n == 0)
        return;'''
NODEDB_COMMIT_KEY_SAFE = b'''void NodeDB::commitRemoteKey(NodeNum n, const uint8_t key32[32], KeyCommitTrust trust)
{
    if (!key32 || n == 0 || !HorizonNodeDBGuard::validPublicKey(key32, 32))
        return;'''

NODEDB_EVICTION_OLD = b'''        if (isFull()) {
            LOG_INFO("Node database full: %i nodes, %u bytes free. Erase oldest", numMeshNodes, memGet.getFreeHeap());
            // look for oldest node and erase it
            // Newest-possible sentinel: a zeroed init ranks older than every candidate, so nothing
            // would ever be selected. Keep it maximal even though the index guards below also cover it.
            EvictionRecency oldest = {UINT32_MAX, true};
            EvictionRecency oldestBoring = {UINT32_MAX, true};
            int oldestIndex = -1;
            int oldestBoringIndex = -1;
            for (int i = 1; i < numMeshNodes; i++) {
                const meshtastic_NodeInfoLite *cand = &meshNodes->at(i);
                const bool isFavoriteNode = nodeInfoLiteIsFavorite(cand);
                const bool isIgnored = nodeInfoLiteIsIgnored(cand);
                const bool isVerified = nodeInfoLiteIsKeyManuallyVerified(cand);
                // last_heard, except that nodes heard this boot before the clock became trusted
                // rank by their RAM arrival stamp instead of the 0 in the stored field.
                const EvictionRecency candRecency = evictionRecency(cand);
                // Simply the oldest non-favorite, non-ignored, non-verified node
                if (!isFavoriteNode && !isIgnored && !isVerified &&
                    (oldestIndex == -1 || evictionRecencyOlder(candRecency, oldest))) {
                    oldest = candRecency;
                    oldestIndex = i;
                }
                // The oldest "boring" node
                if (!isFavoriteNode && !isIgnored && cand->public_key.size == 0 &&
                    (oldestBoringIndex == -1 || evictionRecencyOlder(candRecency, oldestBoring))) {
                    oldestBoring = candRecency;
                    oldestBoringIndex = i;
                }
            }
            // if we found a "boring" node, evict it
            if (oldestBoringIndex != -1) {
                oldestIndex = oldestBoringIndex;
            }

            if (oldestIndex != -1) {
                const meshtastic_NodeInfoLite &evicted = meshNodes->at(oldestIndex);
#if WARM_NODE_COUNT > 0
                // Demote to the warm tier so the identity (and crucially the
                // PKI key) outlives the hot-store slot.
                warmStore.absorb(evicted.num, evicted.last_heard, evicted.public_key.size == 32 ? evicted.public_key.bytes : NULL,
                                 evicted.role, warmProtectedCategory(evicted), nodeInfoLiteHasXeddsaSigned(&evicted));
#endif
                eraseNodeSatellites(evicted.num);
                // Shove the remaining nodes down the chain
                for (int i = oldestIndex; i < numMeshNodes - 1; i++) {
                    meshNodes->at(i) = meshNodes->at(i + 1);
                }
                (numMeshNodes)--;
            }
        }
'''
NODEDB_EVICTION_SAFE = b'''        if (isFull()) {
            LOG_WARN("Node database full or low on memory; refusing new node");
            HorizonStorageFault::noteRadioAdmissionBlocked();
            return nullptr;
        }
'''
NODEDB_APPEND_COMMENT_OLD = b'''        // Don't append past the end of the vector. The protected-node cap
        // (numProtectedNodes() <= MAX_NUM_NODES-2) means the eviction above frees
        // a slot in normal operation; this guards the legacy case of a pre-cap
        // database that is full of protected nodes - refuse rather than overrun.'''
NODEDB_APPEND_COMMENT_SAFE = b'''        // Never evict a peer to admit a new one. Keep this additional bound
        // check in case capacity changes between the checks.'''
NODEDB_CLEANUP_OLD = b'''        // Keep ignored (blocked) nodes even without user info: a block set by
        // bare node ID has no NodeInfo and would otherwise be purged here,
        // silently dropping the block.
        if (nodeInfoLiteHasUser(&n) || nodeInfoLiteIsIgnored(&n)) {'''
NODEDB_CLEANUP_SAFE = b'''        // A key or a private conversation can exist without NodeInfo. Keep
        // every real node, including keyless entries; only blank slots go.
        if (n.num != 0) {'''
NODEDB_SELFCARE_OLD = b'''    const NodeNum self = getNodeNum();
    const bool nodesOverCap = numMeshNodes > MAX_NUM_NODES;

    // Confirm self is present'''
NODEDB_SELFCARE_SAFE = b'''    const NodeNum self = getNodeNum();
    // Never truncate an over-cap file or evict a peer to make room for self.
    // Keep the on-disk file, use temporary defaults and surface the fault.
    if (numMeshNodes > MAX_NUM_NODES || (numMeshNodes > 0 && !getMeshNode(self) && isFull())) {
        LOG_ERROR("NodeDB cannot fit all peers and self; preserve file and block writes");
        horizonNodeDBGate.reject();
        installDefaultNodeDatabase();
    }
    const bool nodesOverCap = numMeshNodes > MAX_NUM_NODES;

    // Confirm self is present'''
NODEDB_SELF_KEY_OLD = b'''    meshtastic_NodeInfoLite *selfNode = getMeshNode(self);
    if (!selfNode && numMeshNodes > 0) {
        LOG_WARN("NodeDB self-care: self 0x%08x absent from DB, re-adding", (unsigned)self);
    } else if (selfNode && owner.public_key.size == 32 && selfNode->public_key.size == 32 &&
               memcmp(selfNode->public_key.bytes, owner.public_key.bytes, 32) != 0) {
        LOG_WARN("NodeDB self-care: self 0x%08x key mismatch, refreshing", (unsigned)self);
    }'''
# Kept byte-for-byte so firmware trees patched by 266ff29 can be upgraded or
# reverted only with their verified original backup.
NODEDB_SELF_KEY_SAFE = b'''    meshtastic_NodeInfoLite *selfNode = getMeshNode(self);
    if (selfNode && owner.public_key.size == 32 && selfNode->public_key.size == 32 &&
        memcmp(selfNode->public_key.bytes, owner.public_key.bytes, 32) != 0) {
        LOG_ERROR("NodeDB self key mismatch; preserve file and block writes");
        horizonNodeDBGate.reject();
        installDefaultNodeDatabase();
        selfNode = nullptr;
    } else if (!selfNode && numMeshNodes > 0) {
        LOG_WARN("NodeDB self-care: self 0x%08x absent from DB, re-adding", (unsigned)self);
    }'''
NODEDB_SELF_KEY_GUARDED = b'''    meshtastic_NodeInfoLite *selfNode = getMeshNode(self);
    // CopyUserToNodeInfoLite would overwrite even a good stored key with an
    // absent or malformed owner key. Check both tiers before self promotion.
    bool horizonOwnKeyMismatch = selfNode && selfNode->public_key.size == 32 &&
        (owner.public_key.size != 32 || memcmp(selfNode->public_key.bytes, owner.public_key.bytes, 32) != 0);
#if WARM_NODE_COUNT > 0
    uint8_t horizonWarmSelfKey[32];
    if (!selfNode && warmStore.copyKey(self, horizonWarmSelfKey))
        horizonOwnKeyMismatch = owner.public_key.size != 32 || memcmp(horizonWarmSelfKey, owner.public_key.bytes, 32) != 0;
#endif
    // An absent key is legitimate on a fresh device; partial or all-zero keys
    // are not. A saved key in either tier must agree even if owner is keyless.
    if (!HorizonNodeDBGuard::validPublicKey(owner.public_key.bytes, owner.public_key.size) || horizonOwnKeyMismatch) {
        LOG_ERROR("NodeDB self key invalid or mismatched; preserve files and block writes");
        horizonNodeDBGate.reject();
        installDefaultNodeDatabase();
        selfNode = nullptr;
    } else if (!selfNode && numMeshNodes > 0) {
        LOG_WARN("NodeDB self-care: self 0x%08x absent from DB, re-adding", (unsigned)self);
    }'''
NODEDB_IDENTITY_OLD = b'''    if (getMeshNode(oldNodeNum) != NULL) {
        LOG_DEBUG("Old node num 0x%08x now 0x%08x, remove stale identity", oldNodeNum, newNodeNum);
        removeNodeByNum(oldNodeNum);'''
NODEDB_IDENTITY_SAFE = b'''    // Boot-time identity changes can remove the old row or overwrite a row
    // at the newly derived number, including a key promoted from warm. Preserve
    // both on-disk stores for offline inspection if either number is present.
    bool horizonIdentityCollision = getMeshNode(oldNodeNum) || getMeshNode(newNodeNum);
#if WARM_NODE_COUNT > 0
    horizonIdentityCollision = horizonIdentityCollision || warmStore.contains(oldNodeNum) || warmStore.contains(newNodeNum);
#endif
    if (horizonNodeDBGate.isLoading() && horizonIdentityCollision) {
        LOG_ERROR("Node identity changed at boot; preserve NodeDB file and block writes");
        horizonNodeDBGate.reject();
    }
    if (getMeshNode(oldNodeNum) != NULL) {
        LOG_DEBUG("Old node num 0x%08x now 0x%08x, remove stale identity", oldNodeNum, newNodeNum);
        removeNodeByNum(oldNodeNum);'''
NODEDB_RX_FULL_OLD = b'''            if (isFull()) {
                if (Throttle::isWithinTimespanMs(lastFullEvictionMs, NODEDB_FULL_EVICTION_INTERVAL_MS)) {'''
NODEDB_RX_FULL_SAFE = b'''            if (isFull()) {
                // This branch can return before getOrCreateMeshNode sees it.
                HorizonStorageFault::noteRadioAdmissionBlocked();
                if (Throttle::isWithinTimespanMs(lastFullEvictionMs, NODEDB_FULL_EVICTION_INTERVAL_MS)) {'''
NODEDB_WARM_LOAD_OLD = b'''    warmStore.load();'''
NODEDB_WARM_LOAD_SAFE = b'''    warmStore.load();
    if (HorizonStorageFault::warmLoadFailed()) {
        LOG_ERROR("WarmStore load uncertain; preserve both stores and block NodeDB writes");
        horizonNodeDBGate.reject();
    }'''
NODEDB_SELFCARE_WARM_OLD = b'''        saveNodeDatabaseToDisk();
#if WARM_NODE_COUNT > 0
        warmStore.saveIfDirty();
#endif'''
NODEDB_SELFCARE_WARM_SAFE = b'''        // A successful NodeDB save commits the warm tier itself. Never write
        // it separately after a failed/deferred NodeDB save.
        saveNodeDatabaseToDisk();'''
NODEDB_SIZE_OLD = b'''    size_t nodeDatabaseSize;
    pb_get_encoded_size(&nodeDatabaseSize, meshtastic_NodeDatabase_fields, &nodeDatabase);
''' + NODEDB_WRITE_SAFE
NODEDB_SIZE_SAFE = b'''    size_t nodeDatabaseSize = 0;
    const bool horizonSized = pb_get_encoded_size(&nodeDatabaseSize, meshtastic_NodeDatabase_fields, &nodeDatabase);
    // Do not open a file if sizing failed. Re-encode against a readback of
    // the temporary file before replacing the original; SafeFile's 8-bit XOR
    // alone can accept paired corruption and then lose a promoted warm key.
    bool ok = horizonSized && HorizonNodeDBSave::save(nodeDatabaseFileName, nodeDatabaseSize,
                                                    &meshtastic_NodeDatabase_msg, &nodeDatabase);
    if (!ok)
        HorizonStorageFault::noteRadioSaveFailure();'''
NODEDB_WARM_COMMIT_OLD = NODEDB_WARM_COMMENT_SAFE + b'''
    warmStore.saveIfDirty();'''
NODEDB_WARM_COMMIT_SAFE = b'''    // A warm take can move a key to the hot DB. Do not persist its removal
    // unless nodes.proto was successfully committed first; retry either failure.
    if (ok && !warmStore.saveIfDirty()) {
        HorizonStorageFault::noteRadioSaveFailure();
        ok = false;
    }'''

# Exact load/warm guard as published in 266ff29/9105d6e. Its prior self-key
# replacement is upgraded below rather than silently treated as unknown.
NODEDB_LOAD_GUARD_PATCHES = NODEDB_PREVIOUS_PATCHES + (
    (NODEDB_GUARD_INCLUDE_OLD, NODEDB_GUARD_INCLUDE_SAFE, 1),
    (NODEDB_GUARD_GLOBAL_OLD, NODEDB_GUARD_GLOBAL_SAFE, 1),
    (NODEDB_BEGIN_LOAD_OLD, NODEDB_BEGIN_LOAD_SAFE, 1),
    (NODEDB_AUTO_RESET_OLD, NODEDB_AUTO_RESET_SAFE, 1),
    (NODEDB_LOAD_OPEN_OLD, NODEDB_LOAD_OPEN_SAFE, 1),
    (NODEDB_LOAD_DECODE_OLD, NODEDB_LOAD_DECODE_SAFE, 1),
    (NODEDB_LOAD_DECISION_OLD, NODEDB_LOAD_DECISION_SAFE, 1),
    *NODEDB_SUBDECODE_PATCHES,
    (NODEDB_PUSH_OLD, NODEDB_PUSH_SAFE, 1),
    (NODEDB_BOOT_SAVE_OLD, NODEDB_BOOT_SAVE_SAFE, 1),
    (NODEDB_SAVE_GATE_OLD, NODEDB_SAVE_GATE_SAFE, 1),
    (NODEDB_CLEANUP_OLD, NODEDB_CLEANUP_SAFE, 1),
    (NODEDB_SELFCARE_OLD, NODEDB_SELFCARE_SAFE, 1),
    (NODEDB_SELF_KEY_OLD, NODEDB_SELF_KEY_SAFE, 1),
    (NODEDB_IDENTITY_OLD, NODEDB_IDENTITY_SAFE, 1),
    (NODEDB_RX_FULL_OLD, NODEDB_RX_FULL_SAFE, 1),
    (NODEDB_ADMISSION_ID_OLD, NODEDB_ADMISSION_ID_SAFE, 1),
    (NODEDB_CONTACT_START_OLD, NODEDB_CONTACT_START_SAFE, 1),
    (NODEDB_USER_START_OLD, NODEDB_USER_START_SAFE, 1),
    (NODEDB_COMMIT_KEY_OLD, NODEDB_COMMIT_KEY_SAFE, 1),
    (NODEDB_EVICTION_OLD, NODEDB_EVICTION_SAFE, 1),
    (NODEDB_APPEND_COMMENT_OLD, NODEDB_APPEND_COMMENT_SAFE, 1),
    (NODEDB_WARM_LOAD_OLD, NODEDB_WARM_LOAD_SAFE, 1),
    (NODEDB_SELFCARE_WARM_OLD, NODEDB_SELFCARE_WARM_SAFE, 1),
    (NODEDB_SIZE_OLD, NODEDB_SIZE_SAFE, 1),
    (NODEDB_WARM_COMMIT_OLD, NODEDB_WARM_COMMIT_SAFE, 1),
)
NODEDB_PATCHES = NODEDB_LOAD_GUARD_PATCHES + (
    (NODEDB_SELF_KEY_SAFE, NODEDB_SELF_KEY_GUARDED, 1),
)

# Prior storage-protection patch remains accepted for verified upgrades.
NODEDB_PREVIOUS_BOOT_PATCHES = NODEDB_PATCHES
NODEDB_EARLY_CLAMP = b'''    // Coerce LoRa config fields derived from presets while bootstrapping.
    // Some clients/UI components display bandwidth/spread_factor directly from config even in preset mode.
    if (config.has_lora && config.lora.use_preset) {
        RadioInterface::clampConfigLora(config.lora);
    }
'''
NODEDB_PATCHES = NODEDB_PATCHES + (
    (NODEDB_EARLY_CLAMP, b"    // Horizon: clamp after channels are loaded and indexed in resetRadioConfig().\n", 1),
    (b"    channels.onConfigChanged();\n\n    // Update the global myRegion",
     b"    channels.onConfigChanged();\n\n" + NODEDB_EARLY_CLAMP + b"\n    // Update the global myRegion", 1),
)

LEGACY_CALLBACK_OLD = b'''        if (istream->bytes_left && pb_decode(istream, meshtastic_NodeInfoLite_Legacy_fields, &node))
            vec->push_back(node);'''
LEGACY_CALLBACK_SAFE = b'''        if (istream->bytes_left) {
            if (!pb_decode(istream, meshtastic_NodeInfoLite_Legacy_fields, &node))
                return false;
            if (node.num == 0 || node.num == UINT32_MAX || vec->size() >= static_cast<size_t>(MAX_NUM_NODES))
                return false; // no invalid or partial over-cap migration
            for (const auto &existing : *vec)
                if (existing.num == node.num)
                    return false;
            if (node.has_user && node.user.public_key.size != 0 && node.user.public_key.size != 32)
                return false;
            if (node.has_user && node.user.public_key.size == 32 &&
                std::all_of(node.user.public_key.bytes, node.user.public_key.bytes + 32, [](uint8_t b) { return b == 0; }))
                return false;
            vec->push_back(node);
        }'''
LEGACY_CEILING_OLD = b'''    const size_t legacyBufSize = legacyEmptyEncoded + (MAX_NUM_NODES * meshtastic_NodeInfoLite_Legacy_size);'''
LEGACY_CEILING_SAFE = b'''    const size_t legacyBufSize = legacyEmptyEncoded +
        (static_cast<size_t>(MAX_NUM_NODES) * (meshtastic_NodeInfoLite_Legacy_size + 6));'''
LEGACY_VALIDATE_OLD = b'''    if (legacyState != LoadFileResult::LOAD_SUCCESS) {
        LOG_ERROR("Failed to load NodeDatabase via legacy descriptor; installing default");'''
LEGACY_VALIDATE_SAFE = b'''    if (legacyState != LoadFileResult::LOAD_SUCCESS || legacyDb.version != nodeDatabase.version ||
        legacyDb.nodes.size() > static_cast<size_t>(MAX_NUM_NODES)) {
        LOG_ERROR("Failed to completely load NodeDatabase via legacy descriptor");'''
LEGACY_PATCHES = (
    (LEGACY_CALLBACK_OLD, LEGACY_CALLBACK_SAFE, 1),
    (LEGACY_CEILING_OLD, LEGACY_CEILING_SAFE, 1),
    (LEGACY_VALIDATE_OLD, LEGACY_VALIDATE_SAFE, 1),
)


# WarmNodeStore is a separate file: a node promoted from warm to hot must not
# lose the old warm snapshot after a failed/partial load or a short write.
WARM_INCLUDE_OLD = b'#include "FSCommon.h"\n'
WARM_INCLUDE_SAFE = WARM_INCLUDE_OLD + b'''#if !defined(ARCH_ESP32) || !defined(FSCom)
#error "Horizon WarmStore guard requires ESP32 LittleFS"
#endif
#include "horizon/HorizonNodeDBGuard.h"
#include "horizon/HorizonAtomicFile.h"
'''
WARM_FILE_OLD = b'static const char *warmFileName = "/prefs/warm.dat";'
WARM_FILE_SAFE = WARM_FILE_OLD + b'''
// Set only after a complete verified load, or a proven absent file.
static std::atomic<bool> horizonWarmLoadSafe{false};'''
WARM_LOAD_OLD = b'''void WarmNodeStore::load()
{
    if (!entries)
        return;
    // Clear first - all failure paths below then correctly represent "empty",
    // even if load() is called on an already-used instance.
    memset(entries, 0, WARM_NODE_COUNT * sizeof(WarmNodeEntry));
    concurrency::LockGuard g(spiLock);
    auto f = FSCom.open(warmFileName, FILE_O_READ);
    if (!f)
        return;
    WarmStoreHeader h;
    if ((size_t)f.read((uint8_t *)&h, sizeof(h)) != sizeof(h)) {
        f.close();
        LOG_WARN("WarmStore: %s header read failed, starting empty", warmFileName);
        return;
    }
    // Older snapshots are still accepted: same record size, fewer metadata bits in
    // last_heard. Both are normalised to the current format below.
    const bool known = h.magic == WARM_STORE_MAGIC || h.magic == WARM_STORE_MAGIC_V2 || h.magic == WARM_STORE_MAGIC_V1;
    const WarmFormat fmt = h.magic == WARM_STORE_MAGIC_V1   ? WarmFormat::V1
                           : h.magic == WARM_STORE_MAGIC_V2 ? WarmFormat::V2
                                                            : WarmFormat::Current;
    const bool legacy = fmt != WarmFormat::Current;
    if (!known || h.entrySize != sizeof(WarmNodeEntry) || h.count > WARM_NODE_COUNT) {
        f.close();
        LOG_WARN("WarmStore: %s header invalid (magic=0x%08x entrySize=%u count=%u), starting empty", warmFileName, h.magic,
                 h.entrySize, h.count);
        return;
    }
    if (h.count) {
        const size_t len = (size_t)h.count * sizeof(WarmNodeEntry);
        const bool readOk = (size_t)f.read((uint8_t *)entries, len) == len;
        f.close();
        if (!readOk) {
            LOG_WARN("WarmStore: %s entries read failed, starting empty", warmFileName);
            return;
        }
        // CRC covers the bytes as written (v1 still has the old last_heard), so check before migrating.
        if (crc32Buffer(entries, len) != h.crc) {
            LOG_WARN("WarmStore: %s CRC mismatch, starting empty", warmFileName);
            memset(entries, 0, WARM_NODE_COUNT * sizeof(WarmNodeEntry));
            return;
        }
        // Normalise older records, then mark dirty so save() rewrites in the current format:
        // v1's timestamp would be misread as role/protected, v2's bit 6 as an unverified signer.
        if (fmt == WarmFormat::V1) {
            for (size_t i = 0; i < WARM_NODE_COUNT; i++)
                if (entries[i].num)
                    entries[i].last_heard = 0;
            dirty = true;
        } else if (fmt == WarmFormat::V2) {
            for (size_t i = 0; i < WARM_NODE_COUNT; i++)
                if (entries[i].num)
                    entries[i].last_heard &= ~(WARM_XEDDSA_SIGNED_MASK << WARM_XEDDSA_SIGNED_SHIFT);
            dirty = true;
        }
    } else {
        f.close();
    }
    LOG_INFO("WarmStore: loaded %u warm nodes from %s%s", h.count, warmFileName,
             legacy ? " (migrated from an older format)" : "");
}'''
WARM_LOAD_SAFE = b'''void WarmNodeStore::load()
{
    // There is only one plaintext boot load on the supported ESP target.
    horizonWarmLoadSafe.store(false, std::memory_order_release);
    if (!entries) {
        HorizonStorageFault::noteWarmLoadFailure();
        return;
    }
    memset(entries, 0, WARM_NODE_COUNT * sizeof(WarmNodeEntry));
    auto fail = [this]() {
        memset(entries, 0, WARM_NODE_COUNT * sizeof(WarmNodeEntry));
        HorizonStorageFault::noteWarmLoadFailure();
    };
    concurrency::LockGuard g(spiLock);
    const auto presence = HorizonNodeDBGuard::probe(warmFileName);
    if (presence == HorizonNodeDBGuard::Presence::Missing) {
        horizonWarmLoadSafe.store(true, std::memory_order_release);
        return;
    }
    if (presence != HorizonNodeDBGuard::Presence::Present) {
        LOG_ERROR("WarmStore: presence unknown; preserve file");
        fail();
        return;
    }
    auto f = FSCom.open(warmFileName, FILE_O_READ);
    if (!f) {
        LOG_ERROR("WarmStore: open failed; preserve file");
        fail();
        return;
    }
    WarmStoreHeader h{};
    if (f.isDirectory() || f.size() < sizeof(h) || (size_t)f.read((uint8_t *)&h, sizeof(h)) != sizeof(h)) {
        f.close();
        LOG_ERROR("WarmStore: header read failed; preserve file");
        fail();
        return;
    }
    const bool known = h.magic == WARM_STORE_MAGIC || h.magic == WARM_STORE_MAGIC_V2 || h.magic == WARM_STORE_MAGIC_V1;
    const WarmFormat fmt = h.magic == WARM_STORE_MAGIC_V1   ? WarmFormat::V1
                           : h.magic == WARM_STORE_MAGIC_V2 ? WarmFormat::V2
                                                            : WarmFormat::Current;
    const bool legacy = fmt != WarmFormat::Current;
    if (!known || h.reserved != 0 || h.entrySize != sizeof(WarmNodeEntry) || h.count > WARM_NODE_COUNT ||
        f.size() != sizeof(h) + (size_t)h.count * sizeof(WarmNodeEntry)) {
        f.close();
        LOG_ERROR("WarmStore: invalid size or header; preserve file");
        fail();
        return;
    }
    const size_t len = (size_t)h.count * sizeof(WarmNodeEntry);
    if (len && (size_t)f.read((uint8_t *)entries, len) != len) {
        f.close();
        LOG_ERROR("WarmStore: entries read failed; preserve file");
        fail();
        return;
    }
    f.close();
    // Also validate the CRC of an empty snapshot. CRC is not authentication.
    if (crc32Buffer(entries, len) != h.crc) {
        LOG_ERROR("WarmStore: CRC mismatch; preserve file");
        fail();
        return;
    }
    for (size_t i = 0; i < h.count; ++i) {
        if (entries[i].num == 0 || entries[i].num == UINT32_MAX) {
            LOG_ERROR("WarmStore: invalid node number; preserve file");
            fail();
            return;
        }
        for (size_t j = 0; j < i; ++j) {
            if (entries[j].num == entries[i].num) {
                LOG_ERROR("WarmStore: duplicate node; preserve file");
                fail();
                return;
            }
        }
    }
    if (fmt == WarmFormat::V1) {
        for (size_t i = 0; i < h.count; ++i)
            entries[i].last_heard = 0;
        dirty = h.count != 0;
    } else if (fmt == WarmFormat::V2) {
        for (size_t i = 0; i < h.count; ++i)
            entries[i].last_heard &= ~(WARM_XEDDSA_SIGNED_MASK << WARM_XEDDSA_SIGNED_SHIFT);
        dirty = h.count != 0;
    }
    horizonWarmLoadSafe.store(true, std::memory_order_release);
    LOG_INFO("WarmStore: loaded %u warm nodes from %s%s", h.count, warmFileName,
             legacy ? " (migrated from an older format)" : "");
}'''
WARM_SAVE_OLD = b'''bool WarmNodeStore::save()
{
    if (!entries)
        return false;
    if (!powerHAL_isPowerLevelSafe()) {
        LOG_ERROR("Trying to save WarmStore on unsafe device power level");
        return false;
    }

    std::vector<WarmNodeEntry> packed(WARM_NODE_COUNT);
    WarmStoreHeader h;
    h.magic = WARM_STORE_MAGIC;
    h.reserved = 0;
    h.count = packEntries(entries, packed.data());
    h.entrySize = sizeof(WarmNodeEntry);
    h.crc = crc32Buffer(packed.data(), h.count * sizeof(WarmNodeEntry));

    // SafeFile already does its own spiLock in its constructor and close().
    // Avoid nesting spiLocks, as this will hang until watchdog reset!

    {
        concurrency::LockGuard g(spiLock);
        FSCom.mkdir("/prefs");
    }

    auto f = SafeFile(warmFileName, false);

    {
        concurrency::LockGuard g(spiLock);
        f.write((const uint8_t *)&h, sizeof(h));
        f.write((const uint8_t *)packed.data(), h.count * sizeof(WarmNodeEntry));
    }

    bool ok = f.close();
    if (!ok)
        LOG_ERROR("WarmStore: can't write %s", warmFileName);
    else
        LOG_DEBUG("WarmStore: saved %u warm nodes to %s", h.count, warmFileName);
    return ok;
}'''
WARM_SAVE_SAFE = b'''bool WarmNodeStore::save()
{
    if (!entries || !horizonWarmLoadSafe.load(std::memory_order_acquire)) {
        LOG_ERROR("WarmStore: save blocked after uncertain load");
        HorizonStorageFault::noteRadioSaveFailure();
        return false;
    }
    if (!powerHAL_isPowerLevelSafe()) {
        LOG_ERROR("Trying to save WarmStore on unsafe device power level");
        HorizonStorageFault::noteRadioSaveFailure();
        return false;
    }

    std::vector<WarmNodeEntry> packed(WARM_NODE_COUNT);
    WarmStoreHeader h{};
    h.magic = WARM_STORE_MAGIC;
    h.reserved = 0;
    h.count = packEntries(entries, packed.data());
    h.entrySize = sizeof(WarmNodeEntry);
    const size_t len = (size_t)h.count * sizeof(WarmNodeEntry);
    h.crc = crc32Buffer(packed.data(), len);
    {
        concurrency::LockGuard g(spiLock);
        FSCom.mkdir("/prefs");
    }

    // Compare both the header and packed records byte-for-byte after closing
    // and reopening the temp. Unlike the upstream XOR, paired corruption does
    // not pass this readback. A failed check must never rename the old file.
    HorizonAtomicFile::CheckedTemp f(warmFileName);
    const auto *headerBytes = reinterpret_cast<const uint8_t *>(&h);
    const auto *entryBytes = reinterpret_cast<const uint8_t *>(packed.data());
    const bool committed = f.write(headerBytes, sizeof(h)) && f.write(entryBytes, len) && f.beginVerify() &&
                           f.compare(headerBytes, sizeof(h)) && f.compare(entryBytes, len) && f.commit();
    if (!committed) {
        LOG_ERROR("WarmStore: can't write %s", warmFileName);
        HorizonStorageFault::noteRadioSaveFailure();
    } else {
        LOG_DEBUG("WarmStore: saved %u warm nodes to %s", h.count, warmFileName);
    }
    return committed;
}'''
WARM_PATCHES = (
    (WARM_INCLUDE_OLD, WARM_INCLUDE_SAFE, 1),
    (WARM_FILE_OLD, WARM_FILE_SAFE, 1),
    (WARM_LOAD_OLD, WARM_LOAD_SAFE, 1),
    (WARM_SAVE_OLD, WARM_SAVE_SAFE, 1),
)


def normalized_source(raw, path):
    """Reject mixed/unsupported line endings; preserve a Windows checkout's CRLF."""
    crlf = raw.count(b"\r\n")
    text = raw.replace(b"\r\n", b"\n")
    if b"\r" in text or (crlf and crlf != raw.count(b"\n")):
        raise ValueError(f"{path}: смешанные или неподдерживаемые окончания строк")
    return text, b"\r\n" if crlf else b"\n"


def replace_checked(text, patches, reverse=False):
    sequence = reversed(patches) if reverse else patches
    for original, safe, expected in sequence:
        source, dest = (safe, original) if reverse else (original, safe)
        if text.count(source) != expected:
            raise ValueError("не совпадает число участков для патча")
        text = text.replace(source, dest)
    return text


def classify_managed(raw, path, digest, patches, previous=()):
    """Accept only the pin, this exact patch, or an explicitly known prior patch."""
    text, newline = normalized_source(raw, path)
    if hashlib.sha256(text).hexdigest() == digest:
        patched = replace_checked(text, patches)
        return "stock", patched.replace(b"\n", newline)
    for candidate in (patches, *previous):
        try:
            restored = replace_checked(text, candidate, reverse=True)
            if hashlib.sha256(restored).hexdigest() != digest or replace_checked(restored, candidate) != text:
                continue
            if candidate is patches:
                return "patched", raw
            upgraded = replace_checked(restored, patches)
            return "upgrade", upgraded.replace(b"\n", newline)
        except ValueError:
            pass
    raise ValueError(f"{path}: исходник не совпадает с проверенным Meshtastic v2.8.1 или нашим патчем")


def read_regular(path, required=True):
    if os.path.islink(path):
        raise ValueError(f"отказ работать с символьной ссылкой: {path}")
    if not os.path.exists(path):
        if required:
            raise ValueError(f"не найден файл {path}")
        return None
    if not os.path.isfile(path):
        raise ValueError(f"это не обычный файл: {path}")
    with open(path, "rb") as f:
        return f.read()


def prepare_managed(path, digest, patches, revert=False, previous=()):
    """Preflight all managed files before making any overlay/revert changes."""
    backup = path + ".stock-horizon"
    raw = read_regular(path, required=not revert)
    saved = read_regular(backup, required=False)
    if saved is not None:
        stock, _ = normalized_source(saved, backup)
        if hashlib.sha256(stock).hexdigest() != digest:
            raise ValueError(f"{backup}: резервная копия не совпадает с проверенным оригиналом")
    if raw is None:
        # Only --revert may restore an accidentally removed managed file.
        return {"path": path, "backup": backup, "saved": saved, "raw": None, "state": "missing"}
    state, patched = classify_managed(raw, path, digest, patches, previous=previous)
    if state in ("patched", "upgrade") and saved is None:
        raise ValueError(f"{path}: патч найден, но нет {backup}; откат небезопасен")
    return {"path": path, "backup": backup, "saved": saved, "raw": raw, "state": state, "patched": patched}


def atomic_write(path, data, mode_source):
    """Never truncate a source/backup on a failed write; make a new mtime for PIO."""
    fd, staged = tempfile.mkstemp(prefix=".horizon-overlay-", dir=os.path.dirname(path))
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(data)
        shutil.copymode(mode_source, staged)
        os.replace(staged, path)
    finally:
        if os.path.exists(staged):
            os.unlink(staged)


def apply_managed(item, dry):
    if item["state"] == "patched":
        print(f"  уже применён: {item['path']}")
        return
    if not dry:
        if read_regular(item["path"]) != item["raw"]:
            raise ValueError(f"{item['path']}: файл изменился после проверки")
        if item["saved"] is None:
            # Exclusive creation never overwrites a backup created since the
            # preflight. If interrupted, an incomplete backup prevents retry.
            with open(item["backup"], "xb") as f:
                f.write(item["raw"])
            shutil.copymode(item["path"], item["backup"])
        elif read_regular(item["backup"]) != item["saved"]:
            raise ValueError(f"{item['backup']}: резервная копия изменилась после проверки")
        atomic_write(item["path"], item["patched"], item["path"])
    print(f"  {'[dry] ' if dry else ''}патч {item['path']}; оригинал .stock-horizon")


def revert_managed(item, dry):
    if item["saved"] is None:
        print(f"  нет {item['backup']} - файл не изменён")
        return
    if not dry:
        if read_regular(item["path"], required=False) != item["raw"] or read_regular(item["backup"]) != item["saved"]:
            raise ValueError(f"{item['path']}: файл или резервная копия изменились после проверки")
        atomic_write(item["path"], item["saved"], item["backup"])
        os.unlink(item["backup"])
    print(f"  {'[dry] ' if dry else ''}revert {item['path']} из .stock-horizon")


def copy_if_changed(src, dst, dry=False):
    """Preserve destination mtime when contents match (incremental builds)."""
    with open(src, "rb") as f:
        data = f.read()
    return write_if_changed(dst, data, dry)


def write_if_changed(dst, data, dry=False):
    try:
        with open(dst, "rb") as f:
            if f.read() == data:
                return False
    except FileNotFoundError:
        pass
    if not dry:
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        with open(dst, "wb") as f:
            f.write(data)
    return True


def copy_tree(src, dst, dry, exclude=()):
    n = 0
    for root, _, files in os.walk(src):
        for fn in files:
            s = os.path.join(root, fn)
            rel = os.path.relpath(s, src)
            d = os.path.join(dst, rel)
            if rel in exclude or "__pycache__" in rel.split(os.sep) or fn.endswith((".pyc", ".pyo")):
                continue
            changed = copy_if_changed(s, d, dry)
            print(("  [dry] " if dry else "  ") + ("copy " if changed else "same ") + rel)
            n += 1
    return n


def main():
    ap = argparse.ArgumentParser(description="Horizon overlay over meshtastic-firmware tree")
    ap.add_argument("--fw", required=True, help="корень дерева прошивки (клон на теге v2.8.1)")
    ap.add_argument("--revert", action="store_true", help="откатить оверлей")
    ap.add_argument("--dry-run", action="store_true", help="только показать действия")
    ap.add_argument("--force", action="store_true", help="игнорировать несовпадение пина device-ui")
    ap.add_argument("--no-bootpatch", action="store_true", help="не трогать libdeps (boot-заливка)")
    ap.add_argument("--panel", choices=("35", "50"), default=None,
                    help="активная панель: 35 (3.5\") или 50 (5.0\"); 7.0\" временно отключена")
    ap.add_argument("--env", default="",
                    help="env Meshtastic, под которым собран/будет собран образ "
                         "(нужен для boot-патча; по умолчанию - из таблицы панели)")
    args = ap.parse_args()
    global ENV
    panel = args.panel
    if not panel and args.env:
        detected = detect_panel(args.env)
        if detected in ("35", "50"):
            panel = detected
        else:
            sys.exit("ОШИБКА: общий env 5.0\"/7.0\" не определяет диагональ. Укажи --panel 50; 7.0\" временно отключена.")
    if not panel and not args.env:
        # Автоопределяем только активные варианты. Старый .pio/build от 7.0"
        # не должен незаметно переключить текущую сборку на неподдерживаемую панель.
        build_dir = os.path.join(os.path.abspath(args.fw), ".pio", "build")
        if os.path.isdir(build_dir):
            for name in sorted(os.listdir(build_dir)):
                hit = detect_panel(name)
                if hit in ("35", "50"):
                    panel = hit
                    print(f"Панель определена по каталогу сборки: {name} -> {hit}")
                    break
        if not panel:
            panel = PANEL
            print(f"Панель не определена - безопасный профиль по умолчанию: {PANEL} (3.5\").")
    if args.env:
        env_panel = detect_panel(args.env)
        if env_panel and env_panel != panel:
            sys.exit(f"ОШИБКА: env {args.env} относится к панели {env_panel}, а выбран профиль {panel}.")
        if not env_panel and panel != "50":
            sys.exit("ОШИБКА: общий RGB env Meshtastic допустим только для панели 5.0\"; для 3.5\" нужен elecrow-adv-35-tft.")
    variant = VARIANTS[panel]
    ENV = args.env or ENVS[panel]
    ENVS[panel] = ENV
    print(f"Панель: CrowPanel Advance {panel[0]}.{panel[1]}\" (env {ENV})")

    fw = os.path.abspath(args.fw)
    if not os.path.isdir(os.path.join(fw, "src", "graphics")):
        sys.exit(f"ОШИБКА: {fw} не похоже на дерево прошивки (нет src/graphics)")

    horizon_dst = os.path.join(fw, "src", "horizon")
    tft_dst = os.path.join(fw, "src", "graphics", "tftSetup.cpp")
    tft_stock = tft_dst + ".stock"
    fs_header = os.path.join(fw, "src", "FSCommon.h")
    nodedb_cpp = os.path.join(fw, "src", "mesh", "NodeDB.cpp")
    legacy_cpp = os.path.join(fw, "src", "mesh", "NodeDBLegacyMigration.cpp")
    warm_cpp = os.path.join(fw, "src", "mesh", "WarmNodeStore.cpp")
    crypto_cpp = os.path.join(fw, "src", "mesh", "CryptoEngine.cpp")
    text_module_cpp = os.path.join(fw, "src", "modules", "TextMessageModule.cpp")

    radio_variant = os.path.join(fw, "variants", "esp32s3", "elecrow_panel", "variant.h")
    radio_items = ([prepare_managed(radio_variant, RADIO_VARIANT_SHA256, RADIO_VARIANT_PATCHES, revert=args.revert, previous=(PREVIOUS_RADIO_VARIANT_PATCHES, RADIO_FACTORY_V1_PATCHES, RADIO_FACTORY_V2_PATCHES))]
                   if os.path.exists(radio_variant) else [])

    channels_cpp = os.path.join(fw, "src", "mesh", "Channels.cpp")
    channel_items = ([prepare_managed(channels_cpp, CHANNELS_SHA256, CHANNELS_PATCHES, revert=args.revert)]
                     if os.path.exists(channels_cpp) else [])

    buzz_cpp = os.path.join(fw, "src", "buzz", "buzz.cpp")
    buzz_items = ([prepare_managed(buzz_cpp, BUZZ_SHA256, BUZZ_PATCHES, revert=args.revert)]
                  if os.path.exists(buzz_cpp) else [])

    stability_items = [
        prepare_managed(path, digest, patches, revert=args.revert,
                        previous=(PREVIOUS_WALLET_TX_DRIVER_PATCHES, PREVIOUS_TX_DRIVER_PATCHES) if patches is TX_DRIVER_PATCHES else ())
        for relative, digest, patches in (
            ("src/mesh/ReliableRouter.cpp", RELIABLE_SHA256, RELIABLE_PATCHES),
            ("src/mesh/NextHopRouter.cpp", NEXT_HOP_SHA256, NEXT_HOP_PATCHES),
            ("src/mesh/RadioLibInterface.cpp", TX_DRIVER_SHA256, TX_DRIVER_PATCHES),
            ("src/RedirectablePrint.cpp", LOG_DRIVER_SHA256, LOG_DRIVER_PATCHES),
        )
        if os.path.exists(path := os.path.join(fw, relative))
    ]
    owner_items = [
        prepare_managed(path, digest, patches, revert=args.revert,
                        previous=(PREVIOUS_MESH_WALLET_PATCHES, PREVIOUS_MESH_TRACE_PATCHES, PREVIOUS_MESH_OWNER_PATCHES) if patches is MESH_OWNER_PATCHES else ())
        for relative, digest, patches in (
            ("src/modules/AdminModule.cpp", ADMIN_SHA256, ADMIN_OWNER_PATCHES),
            ("src/mesh/MeshService.cpp", MESH_SERVICE_SHA256, MESH_OWNER_PATCHES),
        )
        if os.path.exists(path := os.path.join(fw, relative))
    ]

    # Explicit dependency revealed by removing environmental telemetry on35.
    # Older test/minimal trees may have no motion subsystem at all.
    motion_cpp = os.path.join(fw, "src", "motion", "MotionSensor.cpp")
    motion_items = ([prepare_managed(motion_cpp, MOTION_SHA256, MOTION_PATCHES, revert=args.revert)]
                    if os.path.exists(motion_cpp) else [])

    # Preflight installed device-ui before any firmware modifications.
    # No dependencies yet: overlay may prepare a source tree, but must be rerun
    # after pio pkg install (the build helper already enforces that order).
    import importlib.util
    from types import SimpleNamespace
    spec = importlib.util.spec_from_file_location("horizon_deviceui_text", os.path.join(REPO, "fw", "deviceui_text.py"))
    deviceui_text = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(deviceui_text)
    ui_manager = SimpleNamespace(prepare_managed=prepare_managed)
    ui_roots = deviceui_text.installed(os.path.join(fw, ".pio", "libdeps", ENV))
    ui_items = [item for root in ui_roots
                for item in deviceui_text.prepare(root, ui_manager, revert=args.revert)]
    # Retire the 2.8.2 RGB patch in existing libdeps, not just clean installs.
    rgb_items = []
    if panel in ("50", "70"):
        rgb_spec = importlib.util.spec_from_file_location("horizon_rgb_cache", os.path.join(REPO, "fw", "rgb_cache.py"))
        rgb_cache = importlib.util.module_from_spec(rgb_spec)
        rgb_spec.loader.exec_module(rgb_cache)
        rgb_roots = rgb_cache.installed(os.path.join(fw, ".pio", "libdeps", ENV))
        rgb_items = [item for root in rgb_roots
                     for item in rgb_cache.prepare(root, ui_manager, revert=True)]
        if not rgb_roots:
            print("WARNING: LovyanGFX not installed; retired RGB patch removal not verified; rerun after pkg install")
    if not ui_roots:
        print("WARNING: device-ui not installed; text safety patch NOT applied; rerun after pkg install")

    if args.revert:
        # Отказ до любых изменений, если бекап повреждён или управляемый
        # исходник был изменён: чужую работу нельзя молча перезаписать.
        fs_item = prepare_managed(fs_header, FS_SHA256, FS_PATCHES, revert=True)
        nodedb_item = prepare_managed(nodedb_cpp, NODEDB_SHA256, NODEDB_PATCHES, revert=True,
                                      previous=(NODEDB_PREVIOUS_BOOT_PATCHES, NODEDB_LOAD_GUARD_PATCHES, NODEDB_PREVIOUS_PATCHES))
        legacy_item = prepare_managed(legacy_cpp, LEGACY_SHA256, LEGACY_PATCHES, revert=True)
        warm_item = prepare_managed(warm_cpp, WARM_SHA256, WARM_PATCHES, revert=True)
        crypto_item = prepare_managed(crypto_cpp, CRYPTO_SHA256, CRYPTO_PATCHES, revert=True)
        text_item = prepare_managed(text_module_cpp, TEXT_MODULE_SHA256, TEXT_MODULE_PATCHES, revert=True)
        for item in ui_items + rgb_items + motion_items + radio_items + buzz_items + channel_items + owner_items + stability_items:
            revert_managed(item, args.dry_run)
        if os.path.isfile(tft_stock):
            if not args.dry_run:
                shutil.copy2(tft_stock, tft_dst)
                os.remove(tft_stock)
            print("  revert src/graphics/tftSetup.cpp из .stock")
        else:
            print("  нет tftSetup.cpp.stock - клей не откатываю")
        revert_managed(fs_item, args.dry_run)
        revert_managed(nodedb_item, args.dry_run)
        revert_managed(legacy_item, args.dry_run)
        revert_managed(warm_item, args.dry_run)
        revert_managed(crypto_item, args.dry_run)
        revert_managed(text_item, args.dry_run)
        if os.path.isdir(horizon_dst):
            if not args.dry_run:
                shutil.rmtree(horizon_dst)
            print("  удалён src/horizon")
        print("Готово. Boot-патч в .pio/libdeps НЕ откатывается (безвреден для стока).")
        return

    # Проверка пина device-ui: наши #ifdef заточены под апстрим f77bb70.
    ini = os.path.join(fw, "platformio.ini")
    try:
        with open(ini, encoding="utf-8") as f:
            ini_txt = f.read()
    except OSError:
        ini_txt = ""
    if DEVICEUI_PIN not in ini_txt:
        msg = (f"ВНИМАНИЕ: в {ini} нет пина device-ui {DEVICEUI_PIN[:7]} "
               f"(ожидалась прошивка {FW_PIN_TAG}). Порт заточен под этот апстрим.")
        if args.force:
            print(msg + " Продолжаю по --force.")
        else:
            sys.exit("ОШИБКА: " + msg + " Проверьте тег либо добавьте --force.")

    # Проверяем управляемые исходники и резервные копии ДО любых изменений,
    # в том числе при --dry-run и --force. Неизвестная прошивка не получит
    # неполный патч. Старый оверлей с FSCom.begin(false) и его бекапом допустим.
    fs_item = prepare_managed(fs_header, FS_SHA256, FS_PATCHES)
    nodedb_item = prepare_managed(nodedb_cpp, NODEDB_SHA256, NODEDB_PATCHES,
                                  previous=(NODEDB_PREVIOUS_BOOT_PATCHES, NODEDB_LOAD_GUARD_PATCHES, NODEDB_PREVIOUS_PATCHES))
    legacy_item = prepare_managed(legacy_cpp, LEGACY_SHA256, LEGACY_PATCHES)
    warm_item = prepare_managed(warm_cpp, WARM_SHA256, WARM_PATCHES)
    crypto_item = prepare_managed(crypto_cpp, CRYPTO_SHA256, CRYPTO_PATCHES)
    text_item = prepare_managed(text_module_cpp, TEXT_MODULE_SHA256, TEXT_MODULE_PATCHES)
    for relative, digest in WRITE_DEPENDENCIES.items():
        dependency = os.path.join(fw, *relative.split("/"))
        text, _ = normalized_source(read_regular(dependency), dependency)
        if hashlib.sha256(text).hexdigest() != digest:
            raise ValueError(f"{dependency}: изменена зависимость безопасной записи")

    for item in rgb_items:
        revert_managed(item, args.dry_run)
    for item in ui_items + motion_items + radio_items + buzz_items + channel_items + owner_items + stability_items:
        apply_managed(item, args.dry_run)

    total = 0
    print("1) src/horizon -> src/horizon:")
    total += copy_tree(os.path.join(REPO, "src", "horizon"), horizon_dst, args.dry_run,
                       exclude=("horizon_target.h",))
    print("2) fw/vendor -> src/horizon (NodeStore):")
    total += copy_tree(os.path.join(REPO, "fw", "vendor"), horizon_dst, args.dry_run)
    print(f"3) config.h (класс панели из {variant}):")
    copy_if_changed(os.path.join(REPO, "variants", variant, "config.h"),
                    os.path.join(horizon_dst, "config.h"), args.dry_run)
    print("  copy config.h")
    total += 1
    print("4) вкус прошивки и профиль панели:")
    target_template = os.path.join(REPO, "fw", "horizon_target_firmware.h")
    with open(target_template, encoding="utf-8") as f:
        target = f.read()
    marker = "// @HORIZON_OVERLAY_PANEL@"
    if target.count(marker) != 1:
        sys.exit("ОШИБКА: в шаблоне horizon_target_firmware.h нет единственного маркера панели")
    # Конфликт с чужим -D должен оборвать сборку, а не дать прошивку для
    # неправильной платы. Стоковые env Meshtastic эти флаги не задают.
    profile = (f"#if (defined(HORIZON_PANEL_35) || defined(HORIZON_PANEL_50) || "
               f"defined(HORIZON_PANEL_70)) && !defined(HORIZON_PANEL_{panel})\n"
               f"#error \"Горизонт: панель оверлея {panel} не совпадает с флагом сборки\"\n"
               f"#endif\n#ifndef HORIZON_PANEL_{panel}\n#define HORIZON_PANEL_{panel}\n#endif")
    profile += f'\n#define HORIZON_RADIO_BASE "{FW_PIN_TAG}"'
    write_if_changed(os.path.join(horizon_dst, "horizon_target.h"),
                     target.replace(marker, profile).encode("utf-8"), args.dry_run)
    print(f"  write horizon_target.h (firmware, панель {panel})")
    total += 1
    print("5) клей tftSetup:")
    glue = os.path.join(REPO, "fw", "tftSetup_horizon.cpp")
    need_backup = os.path.isfile(tft_dst) and not os.path.isfile(tft_stock)
    if need_backup and not args.dry_run:
        with open(tft_dst, "rb") as f:
            cur = f.read()
        with open(glue, "rb") as f:
            new = f.read()
        if cur != new:
            shutil.copy2(tft_dst, tft_stock)
            print("  backup tftSetup.cpp.stock")
        else:
            print("  клей уже на месте, бекап не нужен")
    elif os.path.isfile(tft_stock):
        print("  бекап .stock уже есть")
    copy_if_changed(glue, tft_dst, args.dry_run)
    print("  copy tftSetup.cpp (glue)")
    total += 1

    print("6) Безопасное монтирование файловой системы (FSCommon.h):")
    apply_managed(fs_item, args.dry_run)
    total += 1
    print("7) Защита загрузки и записи радио (NodeDB, миграция и warm.dat):")
    apply_managed(nodedb_item, args.dry_run)
    apply_managed(legacy_item, args.dry_run)
    apply_managed(warm_item, args.dry_run)
    total += 3
    print("8) Убрать отдельные секреты и текст из журналов радио:")
    apply_managed(crypto_item, args.dry_run)
    apply_managed(text_item, args.dry_run)
    total += 2

    if not args.no_bootpatch:
        print("9) boot-заливка в установленном device-ui:")
        cands = glob.glob(os.path.join(fw, ".pio", "libdeps", ENV, "*", "include", "graphics",
                                       "driver", "LGFXDriver.h"))
        if not cands:
            print("  ПРОПУСК: libdeps не установлены. Сначала "
                  f"'pio pkg install -e {ENV}', затем повторить overlay.py.")
        for path in cands:
            with open(path, encoding="utf-8") as f:
                s = f.read()
            if BOOT_OLD in s:
                if not args.dry_run:
                    with open(path, "w", encoding="utf-8", newline="") as f:
                        f.write(s.replace(BOOT_OLD, BOOT_NEW))
                print(f"  patched {path}")
            else:
                print(f"  уже чёрный: {path}")

    print(f"Готово: {total} файлов. Дальше: pio run -e {ENV}")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as error:
        sys.exit(f"ОШИБКА: {error}")
