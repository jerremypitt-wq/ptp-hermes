#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Горизонт» - реализация вида.
#ifdef HORIZON_UI

#if defined(ARDUINO_ARCH_ESP32) && __has_include(<mbedtls/sha256.h>)
#include <mbedtls/sha256.h>
#define HORIZON_MAP_CHANNEL_DIGEST 1
#endif
#include "horizon/HzWalletDecimal.h"
#include "horizon/HzWalletKeyExchange.h"
#include "horizon/HorizonView.h"
#include "horizon/HorizonActivity.h"
#include "horizon/HorizonProfileRuntime.h"
#include "horizon/HzDossierProfileMap.h"
#ifdef HORIZON_ENABLE_MESHTASTIC_AUTH_CONTEXT
#include "horizon/HzPendingTextAuth.h"
#include "mesh/NodeDB.h" // авторитетный ключ и signer-state после проверки Router
#endif
#include "horizon/HorizonMeshtasticRadio.h"
#include "horizon/HorizonMeshtasticRx.h"
#include "horizon/HorizonTimeSync.h"
#include "graphics/driver/DisplayDriver.h"
#include "horizon/HorizonDisplay.h"
#include "horizon/HorizonSound.h"
#include "horizon/HorizonLang.h"    // язык применяется до заставки
#include "horizon/HorizonStrings.h" // kFirmwareVersion в стартовый лог
#include "horizon/HorizonBatteryStats.h"
#include "horizon/HorizonBoard.h"
#include "horizon/HorizonFuel.h"
#include "horizon/HorizonFileParsing.h"
#include "horizon/HorizonRtc.h"
#include "horizon/HorizonStc.h"
#include "horizon/HorizonUI.h"
#include "horizon/HzWalletRuntime.h"
#ifdef HORIZON_PACKET_LINK
#include "horizon/HzScanFlight.h"
#include "horizon/HorizonUsbService.h"
#endif
#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
#include <esp_random.h>
#if __has_include(<esp_app_desc.h>)
#include <esp_app_desc.h>
#define HORIZON_LOG_ELF_SHA 1
#endif
#endif
#include "util/ILog.h"
#include <stdlib.h> // strtoul для разбора маяков
#include <string.h>
#include <time.h>
#include <utility>

// Refuse builds after device-ui reinstall until the checked overlay is rerun.
static_assert(sizeof(((LogMessage *)nullptr)->bytes) == messagePayloadSize + 1,
              "Horizon: apply the pinned device-ui text patch after pkg install");

#if (defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32) || defined(HORIZON_PACKET_LINK)) && \
    __has_include(<esp_system.h>)
#include <esp_system.h>
#define HORIZON_HAS_ESP_RESET_REASON 1
#endif

// Тост при закрытом гейте radioConnected: в прошивке радиомодуль - это сам прибор.
#ifdef HORIZON_PACKET_LINK
#define HZ_NO_LINK "Нет связи"
#else
#define HZ_NO_LINK "Нет связи с радиомодулем"
#endif

HorizonView *HorizonView::gui = nullptr;

// Observe DeviceUI's existing feedback without touching Router or ACK handling.
void horizonUiQueueStatus(unsigned freeSlots, unsigned capacity)
{
    HzWallet::queuePressure().observe(millis(), freeSlots, capacity);
}

// Called synchronously by DeviceUI immediately after packetReceived.
bool horizonUiConsumedPrivate(const void *view)
{
    auto *gui = HorizonView::gui;
    return gui && static_cast<MeshtasticView *>(gui) == view && gui->consumedPrivate_;
}

volatile uint32_t gmUartRxBytes = 0;
volatile uint32_t gmUartRxFrames = 0;

namespace {
// Единственный сетевой формат досье: стабильные ID из активного профиля.
constexpr const char *kLegacyDossierPrefix = "GM:DOSSIER:";
constexpr size_t kLegacyDossierPrefixLen = sizeof("GM:DOSSIER:") - 1;
constexpr const char *kDossierBeaconPrefix = HzDossierIdentity::kPrefix;
constexpr size_t kDossierBeaconPrefixLen = HzDossierIdentity::kPrefixSize;
constexpr uint32_t kBeaconMinIntervalMs = HzPeriodicAnnouncements::minIntervalMs;
static_assert(HzPeriodicAnnouncements::intervalMs < (HzNodeActivity::lastOnlineSecond + 1) * 1000u,
              "contact window must cover a full announcement period");
static_assert(HzPeriodicAnnouncements::intervalMs < HzWallet::kPresenceLifetimeMs, "wallet refresh before expiry");
// Синхронизация времени от мастера: PRIVATE_APP с GMT1 (см. HorizonTimeSync.h).
// Штатные клиенты PRIVATE_APP молча игнорируют - эфир не засоряем.
// Точки карты (см. docs/MAP.md раздел 2): широковещательный текст в канале,
// который ПТП перехватывают и не показывают.
// GM:POI:<id>|<total>|<idx>|<type>|<name>|<x>|<y>|<sender>|<chunk>
// GM:POI2:<id>|<total>|<idx>|<type>|<name>|<x>|<y>|<sender>|<tab>|<chunk>
// GM:POIA:<id>|<total>|<idx>|<type>|<name>|<x>|<y>|<sender>|<tab>|<x2,y2;...>|<chunk>
// GM:POID:<id>|<node>|<rank>
constexpr const char *kPoiPrefix = "GM:POI:";
constexpr size_t kPoiPrefixLen = sizeof("GM:POI:") - 1;
constexpr const char *kPoi2Prefix = "GM:POI2:";
constexpr size_t kPoi2PrefixLen = sizeof("GM:POI2:") - 1;
constexpr const char *kAreaPrefix = "GM:POIA:";
constexpr size_t kAreaPrefixLen = sizeof("GM:POIA:") - 1;
constexpr const char *kPoiDelPrefix = "GM:POID:";
constexpr size_t kPoiDelPrefixLen = sizeof("GM:POID:") - 1;
constexpr size_t kPoiChunkMax = 96; // байт комментария в части (бюджет части - 220)
constexpr uint8_t kPoiTotalMax = 8; // частей максимум
constexpr size_t kPoiRxMax = 4;     // параллельных сборок
constexpr uint32_t kPoiRxTimeoutMs = 120000; // несобранное выкинуть
} // namespace

// Ориентация для конструктора панели (variants/elecrow-adv-35/config.h).
// Вызывается из LGFX-ctor при создании драйвера - к этому моменту
// HorizonView::instance() уже выполнил HorizonConfig::load(), так что
// читаем значение из памяти, без файловой системы.
//
// КНИЖНАЯ ОРИЕНТАЦИЯ - ТОЛЬКО У 3.5" (SPI-панель). На 5"/7" её нет:
//   - панель RGB с кадром в PSRAM, и поворот ломает тайминги RGB-шины;
//   - у 7.0" физически шире, чем выше, - «книжный» экран 480x800 читался
//     бы боком;
//   - у планшета тач GT911 отдаёт координаты в системе панели, а порт
//     ресета/ориентации у него общий с STC.
// Поэтому на 5"/7" значение из конфига ИГНОРИРУЕТСЯ: если в /horizon.cfg
// осталось orientation=1 (например, файл перенесли с 3.5" или остался с
// прежней прошивки), прибор всё равно поднимется в альбомной. Иначе
// получился бы чёрный экран или тач не туда - без возможности войти в
// настройки и вернуть всё назад.
bool horizonIsPortrait(void)
{
#if HORIZON_PANEL_RGB
    return false;
#else
    return HorizonConfig::instance().orientation == 1;
#endif
}

HorizonView &HorizonView::instance(void)
{
    if (!gui) {
        // Конфиг грузим до создания драйвера: от него зависит ориентация.
        HorizonConfig::instance().load();
        // Язык и бренд применяем до первой строки интерфейса: заставка уже
        // должна быть на выбранном языке и с выбранным названием.
        HorizonLang::set((HorizonLang::Lang)HorizonConfig::instance().lang);
        // 3.5" - 480x320 или 320x480; 5"/7" всегда 800x480 (см. horizonIsPortrait).
        // Передаём размеры профиля и в DisplayDriver, а не только в LVGL:
        // device-ui хранит их отдельно от разрешения физической панели.
        uint16_t w = HorizonBoard::nativeWidth(), h = HorizonBoard::nativeHeight();
#if !HORIZON_PANEL_RGB
        if (HorizonConfig::instance().orientation == 1) {
            w = 320;
            h = 480;
        }
#endif
        ILOG_INFO("Horizon: creating view %dx%d", w, h);
        gui = new HorizonView(nullptr, horizonCreateDisplayDriver(w, h));
    }
    return *gui;
}

HorizonView::HorizonView(const DisplayDriverConfig *cfg, DisplayDriver *driver)
    : MeshtasticView(cfg, driver, new GmMeshtasticController)
{
    // Базовый вид хранит сырой указатель на созданный выше контроллер; в
    // существующем пути оба живут до перезагрузки. Адаптер уже содержит
    // единственную базу для чтения, записи и выбора режима лички.
    auto *adapter = static_cast<GmMeshtasticController *>(controller);
    radioTx = adapter;
    nodeSource = adapter;
    nodeWriter = adapter;
    memset(radioCh, 0, sizeof(radioCh));
}

bool HorizonView::clearTransportHistory(void)
{
    return canClearHistory() && radioTx->clearMessageHistory();
}

void HorizonView::init(IClientBase *client)
{
#ifdef HORIZON_PANEL_DEFAULTED
    // Собирали без явного -D HORIZON_PANEL_*: подставлен 7.0". На 5" та же
    // RGB-панель, но телеметрия hw_model будет врать - говорим об этом громко.
    ILOG_WARN("Horizon: профиль платы не задан - принят 7.0\" (HORIZON_PANEL_70)");
#endif
    ILOG_INFO("Horizon: панель %s, интерфейс %dx%d", HorizonBoard::profileName(),
              (int)HorizonBoard::ui().statusH, (int)HorizonBoard::ui().headerH);
    // Причина этой загрузки. Спрашиваем ОДИН раз и до всего остального:
    // позже esp_reset_reason() уже не отличит наш сброс от чужого.
#ifdef HORIZON_HAS_ESP_RESET_REASON
    lastResetReason = (int)esp_reset_reason();
#endif
    ILOG_INFO("Horizon: v%s init, причина перезапуска=%s (%d)", HorizonStrings::kFirmwareVersion,
              resetReasonName(), lastResetReason);
#ifdef HORIZON_LOG_ELF_SHA
    if (const auto *desc = esp_app_get_description()) {
        constexpr char hex[] = "0123456789abcdef";
        char digest[65] = {};
        static_assert(sizeof(desc->app_elf_sha256) == 32, "Unexpected ESP ELF digest size");
        for (size_t i = 0; i < 32; ++i) {
            const uint8_t byte = desc->app_elf_sha256[i];
            digest[2*i] = hex[byte >> 4];
            digest[2*i+1] = hex[byte & 15];
        }
        ILOG_INFO("HZBOOT t=%u ELF file SHA256: %s", (unsigned)millis(), digest);
    }
#endif
    MeshtasticView::init(client);
#ifdef HORIZON_PACKET_LINK
    // В дереве прошивки нет ARCH_ESP32, поэтому TFTDriver не ставит esp_timer
    // для LVGLтика. Без тика lv_tick_get() стоит - а на нём у нас nowMs():
    // tick() вечно возвращается досрочно и UI висит на заставке.
    // Отдаём LVGL часы напрямую через millis() (единственный источник тика
    // в этом вкусе: esp_timer не создан, lv_tick_inc никто не зовёт).
    lv_tick_set_cb([]() -> uint32_t { return millis(); });
#endif
    // У ПТП своя заставка, а ViewController шлёт want_config только при
    // state >= eBootScreenDone (см. ViewController::runOnce). Штатный TFTView
    // выставляет это состояние из таймера заставки - делаем то же самое здесь,
    // иначе конфиг/ноды/сообщения никогда не придут.
    state = MeshtasticView::eBootScreenDone;
    // Яркость/таймаут из конфига
    if (displaydriver) {
        displaydriver->setBrightness(HorizonConfig::instance().brightness);
        displaydriver->setScreenTimeout(HorizonConfig::instance().timeoutSec);
    }

    // --- I2C board peripherals and RTC (Advance 3.5"/5"/7") ---
    // Шину поднимаем до первого обращения к подсветке: после сброса STC
    // держит её выключенной, и без этой строки экран останется чёрным.
    const bool boardI2cReady = HorizonBoard::beginI2C();
    if (boardI2cReady && HORIZON_PANEL_RGB) {
        // The display startup already discovered STC. Do not send another
        // maximum-brightness/touch-enable cycle during view initialization.
        if (!HorizonStc::instance().present() && HorizonStc::instance().family() != HorizonStc::FAMILY_GPIO)
            HorizonStc::instance().begin();
    } else if (HORIZON_PANEL_RGB) {
        ILOG_ERROR("Horizon: shared I2C unavailable; board peripherals not initialized");
    }
    // Put the board in its requested quiet state BEFORE optional probes.
    // An absent fuel gauge must not precede the safety-related OFF commands.
#if HORIZON_PANEL_RGB
    HorizonStc::instance().disableAmplifier();
#endif
    HorizonSound::instance().init();
    if (boardI2cReady) {
        HorizonRtc::instance().begin(); // BM8563 on 3.5"/5"/7"
        HorizonFuel::instance().begin(); // MAX17048: J13 на 3.5", опционально на RGB
    }
    // Время: восстановить сохранённое (перезагрузка без сети не должна
    // ронять часы в нули). Mesh-синхронизация позже уточнит через updateTime.
    uptime.load();
    if (uptime.persistenceBlocked) ILOG_WARN("HZTIME unreadable counter, writes blocked");
    restoreTime();
    // Свой номер - ещё до реставра истории: свои исходящие сразу лягут
    // по собеседникам, а не в «чат с собой» (0 на первом запуске - не беда,
    // лог тогда пуст, а setMyNode позже всё равно переразложит).
    store.setMyNode(HorizonConfig::instance().meshNode);
    const uint32_t archiveStart = millis();
    store.loadMessages(); // история с прошлого запуска: свой лог + штатный /messages
    // (в журнале есть и свои сообщения; кратные копии давит дедуп в addMessage)
    ILOG_INFO("HZSTART archive ms=%u", unsigned(millis() - archiveStart));
    (void)archiveStart;
    store.loadDossier();  // справочник досье (имена свои сразу, не «Meshtastic ****»)
    mapStore.loadAll();     // точки карты /gmmap
    ui = new HorizonUI(this);
    ui->init();
#ifdef HORIZON_PACKET_LINK
    // PacketClient колбэков состояния не шлёт (setNotifyCallback - no-op):
    // внутренний линк жив уже по факту запуска.
    notifyConnected("packet");
#if defined(HORIZON_PANEL_35)
    HorizonUsbService::begin(HorizonStrings::kFirmwareVersion, "35", this);
#elif defined(HORIZON_PANEL_50)
    HorizonUsbService::begin(HorizonStrings::kFirmwareVersion, "50", this);
#endif
#endif
    ILOG_INFO("Horizon: init done");
}

void HorizonView::task_handler(void)
{
    MeshtasticView::task_handler();
    if (!linkStartLogged && configComplete && radioConnected()) {
        linkStartLogged = true;
        ILOG_INFO("HZSTART link ms=%u", (unsigned)millis());
    }
    HorizonSound::instance().tick();
#if HORIZON_PANEL_RGB
    auto &stc = HorizonStc::instance();
    if (stc.needsTick()) stc.tick(millis());
#endif
#if defined(HORIZON_PACKET_LINK) && (defined(HORIZON_PANEL_35) || defined(HORIZON_PANEL_50))
    if (const auto seconds = HorizonUsbService::profileRestartSeconds()) {
        if (ui) ui->showProfileRestart(seconds);
        HorizonUsbService::poll();
        return;
    }
#endif
    if (ui)
        ui->tick();
    // Маяк при старте и изменении досье ставится в очередь сразу. Если
    // предыдущая попытка была менее 5 с назад, запрос остаётся pending и
    // будет отправлен из UI-задачи после окончания ограничителя.
    uint32_t nowMs = millis();
    if (walletDiscoveryReplyAt && static_cast<int32_t>(nowMs - walletDiscoveryReplyAt) >= 0) {
        walletDiscoveryReplyAt = 0;
        walletPresenceGate.requestForNetwork();
    }
    // Request before draining. A delayed reply and a regular refresh then
    // occupy one pending slot, including when radio pressure just cleared.
    periodicAnnouncements.tick(nowMs, ownNode, dossierBeaconGate, walletPresenceGate);
    if (walletPresenceGate.pending())
        flushWalletPresence(nowMs);
    if (ownerSyncGate.pending())
        flushDossierOwner(nowMs);
    if (dossierBeaconGate.pending())
        flushDossierBeacon(nowMs);
    const auto &walletConfig = HorizonConfig::instance();
    if (walletConfig.walletProfilePending && ownNode &&
        (!lastWalletRetryMs || nowMs - lastWalletRetryMs >= 5000)) {
        lastWalletRetryMs = nowMs;
        HzWallet::runtime().open(ownNode);
    }
    walletRecoverTick(nowMs);
    if (contactDiscovery.active()) contactDiscoveryTick(nowMs);
    if (!poiRefresh.wants.empty() || !poiRefresh.pending.empty()) mapRefreshTick(nowMs);
#if defined(HORIZON_PACKET_LINK) && (defined(HORIZON_PANEL_35) || defined(HORIZON_PANEL_50))
    HorizonUsbService::poll();
#endif
    pollBattery(millis());
}

void HorizonView::pollBattery(uint32_t nowMs)
{
    if (batteryProbed && nowMs - lastBatteryMs < 30000)
        return; // чаще раза в 30 с батарею не дёргаем
    ++horizonActivity().batteryPolls;
    batteryProbed = true;
    lastBatteryMs = nowMs;
    // MAX17048 (J13 на 3.5", опционально на RGB) имеет приоритет над делителем.
    // Если датчик не отвечает, используем резервный замер делителя, когда он
    // предусмотрен конкретной сборкой. Неизвестный заряд не превращаем в 0%.
    auto &fuel = HorizonFuel::instance();
    measuredBattery = fuel.poll(false) ? fuel.percent() : -1; // no discharge-rate read in normal operation
    uptime.checkpoint(nowMs);
    if (measuredBattery < 0) {
#if !HORIZON_PANEL_RGB
        // GPIO17/18 are LCD D12/D13 on RGB panels, never ADC inputs.
        gmBatteryPoll(vbat, HorizonConfig::instance().vbatScale);
        if (!vbat.badReads) measuredBattery = vbat.percent;
#endif
    }
}

int HorizonView::batteryMv(void) const
{
    return HorizonFuel::instance().present() ? HorizonFuel::instance().milliVolts() : vbat.battMv;
}

int HorizonView::fuelPercent(void) const
{
    return HorizonFuel::instance().percent();
}

bool HorizonView::fuelPresent(void) const
{
    return HorizonFuel::instance().present();
}

const char *HorizonView::resetReasonName(void) const
{
    // Коды esp_reset_reason_t. Названия - для командира, а не для инженера:
    // «просадка питания» полезнее, чем REASON_BROWNOUT.
    switch (lastResetReason) {
    case 1: return "питание";
    case 2: return "внешний сброс";
    case 3: return "программный сброс";
    case 4: return "аварийный сброс";
    case 5: return "сторож прерываний";
    case 6: return "сторож задачи";
    case 7: return "сторож";
    case 8: return "глубокий сон";
    case 9: return "просадка питания";
    case 10: return "сброс SDIO";
    case 11: return "сброс USB";
    case 12: return "сброс по JTAG";
    case 13: return "сброс по eFuse";
    case 14: return "сбой питания";
    case 15: return "блокировка CPU";
    default: return "другая причина";
    }
}

bool HorizonView::bootReady(void) const
{
    return configComplete && messagesRestored;
}

// ---------------- входящие данные ----------------

#ifdef HORIZON_PACKET_LINK
void HorizonView::setMyInfo(uint32_t nodeNum)
{
#else
void HorizonView::setMyInfo(uint32_t nodeNum, meshtastic_MyNodeInfo_device_id_t device_id)
{
    (void)device_id;
#endif
    if (!nodeNum || nodeNum == UINT32_MAX) return;
    HorizonConfig &cfg = HorizonConfig::instance();
    // Repeated MyInfo is not a new connection. Don't relabel the entire
    // chat history, restart owner retries or broadcast a second greeting.
    if (lastReportedNode == nodeNum && ownNode == nodeNum && cfg.meshNode == nodeNum) return;
    if (ownNode != nodeNum || (lastReportedNode && lastReportedNode != nodeNum)) {
        if (ownNode || lastReportedNode || walletRequest.peer) discardRadioCaches();
        if (groupContacts.clear()) nodesDirty = true;
    }
    lastReportedNode = ownNode = nodeNum;
    store.setMyNode(nodeNum);
    if (cfg.meshNode != nodeNum) {
        cfg.meshNode = nodeNum;
        cfg.save(); // персист: следующая загрузка разложит историю до линка
    }
    if (cfg.meshOwnerManaged) syncDossierOwner();
    ILOG_INFO("Horizon: my node 0x%08x", nodeNum);
    announceDossier(); // радио реально живо - представиться сети
}

void HorizonView::addOrUpdateNode(uint32_t nodeNum, uint8_t channel, uint32_t lastHeard, eRole role, bool hasKey,
                                  bool viaMqtt)
{
    GmMeshtasticRx::noUserSnapshot(*this, nodeNum, channel, lastHeard, static_cast<uint8_t>(role), hasKey, viaMqtt);
}

void HorizonView::addOrUpdateNode(uint32_t nodeNum, uint8_t channel, uint32_t lastHeard, const meshtastic_User &cfg)
{
    GmMeshtasticRx::userSnapshot(*this, nodeNum, channel, lastHeard, cfg);
}

void HorizonView::updateNode(uint32_t nodeNum, uint8_t channel, const meshtastic_User &cfg)
{
    GmMeshtasticRx::userUpdate(*this, nodeNum, channel, cfg);
}

HzNodeWriteResult HorizonView::onRadioNode(const HzRxNodeUpdate &update)
{
    if (!nodeWriter)
        return HzNodeWriteResult::Unavailable;
    HzNodeInfo existing;
    if (update.onlyIfMissing && findNode(update.node, existing)) {
        // Заглушка не меняет имя, ключ или канал; ровно как прежде, только
        // освежаем метку в домене часов панели.
        onRadioHeard(update.node);
        return HzNodeWriteResult::Unchanged;
    }
    // A snapshot without a timestamp must use the same clock as onRadioHeard.
    const uint32_t ref = nodeActivity().now;
    const uint32_t now = ref ? ref : static_cast<uint32_t>(curtime);
    const HzNodeWriteResult result = nodeWriter->upsertNode(
        update, ownNode, now, &groupContacts, [](void *context, uint32_t node) {
            static_cast<HorizonGroupContacts *>(context)->remove(node);
        });
    if (result == HzNodeWriteResult::Inserted || result == HzNodeWriteResult::Updated ||
        result == HzNodeWriteResult::Unchanged) {
        nodesDirty = true;
        if (update.mode != HzNodeUpdateMode::NoUserSnapshot && update.node == ownNode)
            pushOwnerFromDossier(); // после записи своей nodeinfo, как и раньше
    } else if (result == HzNodeWriteResult::Full && !nodeAdmissionBlocked_) {
        // Не спамить на каждый пакет. Сохраняем предупреждение на всю загрузку:
        // освободившееся место не гарантирует повтор пропущенных nodeinfo.
        nodeAdmissionBlocked_ = true;
        nodesDirty = true;
        ILOG_WARN("Horizon: screen node cache full; new nodes were not added (history protection)");
    }
    return result;
}

void HorizonView::updatePosition(uint32_t nodeNum, int32_t lat, int32_t lon, int32_t alt, uint32_t sats,
                                 uint32_t precision)
{
    onRadioPosition({nodeNum, lat, lon, alt, sats, precision});
}

void HorizonView::onRadioPosition(const HzRxPosition &position)
{
    if (nodeWriter)
        nodeWriter->updatePosition(position);
}

#ifdef HORIZON_PACKET_LINK
void HorizonView::updateMetrics(uint32_t nodeNum, uint32_t bat_level, float voltage, float chUtil, float airUtil)
{
    meshtastic_DeviceMetrics metrics{};
    metrics.has_battery_level = (bat_level > 0 && bat_level <= 100);
    metrics.battery_level = bat_level;
    metrics.has_voltage = voltage > 0;
    metrics.voltage = voltage;
    metrics.has_channel_utilization = true;
    metrics.channel_utilization = chUtil;
    metrics.has_air_util_tx = true;
    metrics.air_util_tx = airUtil;
    updateMetrics(nodeNum, metrics);
}
#endif

void HorizonView::updateMetrics(uint32_t nodeNum, const meshtastic_DeviceMetrics &metrics)
{
    GmMeshtasticRx::deviceMetrics(*this, nodeNum, metrics);
}

void HorizonView::onRadioMetrics(const HzRxDeviceMetrics &metrics)
{
    if (nodeWriter)
        nodeWriter->updateMetrics(metrics);
    if (metrics.node == ownNode && (metrics.hasBatteryLevel || metrics.batteryLevel == 101)) {
        // 101 is a power flag, never a percentage or proof of a USB host.
        radioBatteryValid = metrics.hasBatteryLevel && metrics.batteryLevel <= 100;
        if (radioBatteryValid) battery = static_cast<int>(metrics.batteryLevel);
    }
}

void HorizonView::updateSignalStrength(uint32_t nodeNum, int32_t rssi, float snr)
{
    onRadioSignal(nodeNum, rssi, snr);
}

void HorizonView::onRadioSignal(uint32_t node, int32_t rssi, float snr)
{
    if (nodeWriter)
        nodeWriter->updateSignal(node, rssi, snr);
    nodesDirty = true;
}

void HorizonView::updateHopsAway(uint32_t nodeNum, uint8_t hopsAway)
{
    onRadioHops(nodeNum, hopsAway);
}

void HorizonView::onRadioHops(uint32_t node, uint8_t hops)
{
    if (nodeWriter)
        nodeWriter->updateHops(node, hops);
    nodesDirty = true;
}

void HorizonView::updateLastHeard(uint32_t nodeNum)
{
    onRadioHeard(nodeNum);
}

void HorizonView::onRadioHeard(uint32_t node)
{
    // Use the same time base for live receptions and radio snapshots.
    uint32_t now = nodeActivity().now;
    if (!now)
        now = (uint32_t)curtime;
    if (nodeWriter)
        nodeWriter->updateLastHeard(node, now);
    nodesDirty = true;
}

void HorizonView::syncGroupContacts(void)
{
    const HorizonConfig &cfg = HorizonConfig::instance();
    if (observedGeneralCh != cfg.generalCh) {
        if (observedGeneralCh != UINT8_MAX)
            discardRadioCaches();
        observedGeneralCh = cfg.generalCh;
    }
    const uint8_t ch = cfg.groupCh;
    // Не принимать общий/информационный канал за подразделение, даже если в
    // старом файле настроек совпадают индексы. Нужны свежие настройки радио.
    if (!radioConnected() || ch == 0 || ch >= c_max_channels || ch == cfg.generalCh || ch == cfg.announceCh ||
        !radioChKnown[ch] || !radioCh[ch].has_settings || radioCh[ch].role == meshtastic_Channel_Role_DISABLED ||
        (radioCh[ch].role != meshtastic_Channel_Role_PRIMARY && radioCh[ch].role != meshtastic_Channel_Role_SECONDARY) ||
        radioCh[ch].settings.psk.size > sizeof(radioCh[ch].settings.psk.bytes)) {
        if (groupContacts.clear())
            nodesDirty = true;
        return;
    }
    const meshtastic_Channel &c = radioCh[ch];
    const uint8_t *primaryKey = nullptr;
    size_t primaryKeyLen = 0;
    if (c.role == meshtastic_Channel_Role_SECONDARY && c.settings.psk.size == 0) {
        // В Meshtastic пустой PSK вторичного канала наследует ключ основного.
        // Не делаем выводы, пока его настройки ещё не получены или двусмысленны.
        const meshtastic_Channel *primary = nullptr;
        for (uint8_t i = 0; i < c_max_channels; ++i) {
            if (radioChKnown[i] && radioCh[i].role == meshtastic_Channel_Role_PRIMARY) {
                if (primary) {
                    primary = nullptr;
                    break;
                }
                primary = &radioCh[i];
            }
        }
        if (!primary || !primary->has_settings || primary->settings.psk.size > sizeof(primary->settings.psk.bytes)) {
            if (groupContacts.clear())
                nodesDirty = true;
            return;
        }
        primaryKey = primary->settings.psk.bytes;
        primaryKeyLen = primary->settings.psk.size;
    }
    bool aead = false;
#ifdef meshtastic_ChannelSettings_use_aead_tag
    aead = c.settings.use_aead;
#endif
    if (groupContacts.configure(true, ch, c.settings.name, c.settings.id, c.settings.psk.bytes,
                                c.settings.psk.size, static_cast<uint8_t>(c.role), aead, primaryKey, primaryKeyLen))
        nodesDirty = true;
}

void HorizonView::refreshGroupContacts(void)
{
    syncGroupContacts();
}

void HorizonView::packetReceived(const meshtastic_MeshPacket &p)
{
    consumedPrivate_ = false;
    // ViewController stamps lastHeard before delivering position.time.
    clockPositionNode = p.which_payload_variant == meshtastic_MeshPacket_decoded_tag &&
                        p.decoded.portnum == meshtastic_PortNum_POSITION_APP ? p.from : 0;
#ifdef HORIZON_ENABLE_MESHTASTIC_AUTH_CONTEXT
    // ViewController вызывает текстовый callback синхронно после этого метода.
    // Связываем доверие только с тем же payload-буфером и тем же пакетом.
    pendingTextAuth.clear();
    if (p.which_payload_variant == meshtastic_MeshPacket_decoded_tag &&
        p.decoded.portnum == meshtastic_PortNum_TEXT_MESSAGE_APP && p.to == 0xFFFFFFFFu &&
        !p.pki_encrypted && p.xeddsa_signed && nodeDB) {
        meshtastic_NodeInfoLite_public_key_t senderKey{};
        if (nodeDB->copyPublicKeyAuthoritative(p.from, senderKey) &&
            senderKey.size == HzPendingTextAuth::kPublicKeySize &&
            nodeDB->isVerifiedSignerForKey(p.from, senderKey.bytes)) {
            pendingTextAuth.capture(p.from, p.to, p.channel, static_cast<uint8_t>(p.decoded.portnum), p.id,
                                    p.decoded.payload.bytes, true, senderKey.bytes, senderKey.size);
        }
    }
#endif
    syncGroupContacts();
    // Проверяем discriminator ДО чтения union. PKI-личка расшифрована не
    // ключом общего канала, поэтому не подтверждает его участника.
    bool channelDecoded = p.which_payload_variant == meshtastic_MeshPacket_decoded_tag;
#ifdef meshtastic_MeshPacket_pki_encrypted_tag
    channelDecoded = channelDecoded && !p.pki_encrypted;
#else
    // Без признака PKI невозможно отличить личку от пакета канала.
    channelDecoded = false;
#endif
    if (p.from != ownNode && p.channel < c_max_channels &&
        groupContacts.observe(p.from, p.channel, channelDecoded))
        nodesDirty = true;
    if (p.which_payload_variant == meshtastic_MeshPacket_decoded_tag &&
        p.decoded.portnum == meshtastic_PortNum_PRIVATE_APP && handleTimeSync(p)) {
        consumedPrivate_ = true;
        notePacketTools(p); // в статистику пакет идёт, в чат/лог/звук - нет
        return;
    }
    MeshtasticView::packetReceived(p);
    // Синхронизация часов от сети: часы не шли вообще - принять любое валидное
    // время; восстановлены из файла - принять первое время, идущее вперёд.
    // Назад часы по сети не переводим никогда.
    const uint32_t current = getActTime();
    if (HzTimeSync::inRange(p.rx_time) && p.rx_time > current && (current <= 1000000 || timeStale)) {
        setActTime(p.rx_time);
        timeStale = false;
        persistTime();
    }
    notePacketTools(p);
}

void HorizonView::removeNode(uint32_t nodeNum)
{
    onRadioNodeRemoved(nodeNum);
}

void HorizonView::onRadioNodeRemoved(uint32_t node)
{
    groupContacts.remove(node);
    walletRecipients.observe(node, 0, 0);
    if (nodeWriter)
        nodeWriter->removeNode(node);
    nodesDirty = true;
}

#ifndef HORIZON_PACKET_LINK
bool HorizonView::hasKnownNodeForPacket(uint32_t nodeNum) const
{
    HzNodeInfo node;
    return findNode(nodeNum, node);
}
#endif

void HorizonView::newMessage(uint32_t from, uint32_t to, uint8_t ch, const char *msg, uint32_t &msgtime, bool restore)
{
    // ViewController вызывает этот callback отдельно от packetReceived. Не
    // разбирать текст ещё и в packetReceived: были бы дубли истории и звука.
#ifdef HORIZON_ENABLE_MESHTASTIC_AUTH_CONTEXT
    const HzRxPacketAuth transportAuth = pendingTextAuth.consume(from, to, ch, msg, restore);
    GmMeshtasticRx::text(*this, from, to, ch, msg, msgtime, restore, transportAuth);
#else
    GmMeshtasticRx::text(*this, from, to, ch, msg, msgtime, restore);
#endif
}

void HorizonView::onRadioText(HzRxText &message)
{
    const uint32_t from = message.from, to = message.to;
    const uint8_t ch = message.channel;
    const char *msg = message.text;
    uint32_t &msgtime = message.timestamp;
    const bool restore = message.restored;
    if (!msg)
        return;
    // Stable-key envelope is the only accepted dossier protocol. The retired
    // numeric envelope is explicitly consumed and dropped, never shown as chat.
    if (!strncmp(msg, kDossierBeaconPrefix, kDossierBeaconPrefixLen)) {
        handleDossierBeacon(from, ch, msg, !restore);
        return;
    }
    if (!strncmp(msg, kLegacyDossierPrefix, kLegacyDossierPrefixLen))
        return;
    // ВАЖНО: POID проверять раньше POI («GM:POI:» - префикс «GM:POID:»).
    if (!strncmp(msg, kPoiDelPrefix, kPoiDelPrefixLen)) {
        // Удаление точки: в историю/тосты не идёт (тост - только по факту).
        handlePoiDelete(from, to, ch, msg, !restore);
        return;
    }
    if (!strncmp(msg, kPoiPrefix, kPoiPrefixLen) || !strncmp(msg, kPoi2Prefix, kPoi2PrefixLen) ||
        !strncmp(msg, kAreaPrefix, kAreaPrefixLen)) {
        // Точка карты: собрать, в историю/тосты не идёт (тост - только по факту).
        handlePoiBeacon(from, to, ch, msg, !restore);
        return;
    }
    // Ссылка остаётся обычным сообщением. UI сам решит, показать ли её
    // пузырём или тостом, не раскрывая содержимое на экране блокировки.
    if (msgtime < 1000000)
        msgtime = getActTime();
    store.addMessage(from, to, ch, msgtime, msg, !restore, kHzSendOk, 0, !restore);
    msgsDirty = true;
    if (!restore && ui)
        ui->onMessage(from, to, ch, msg, msgtime);
    // Бип на входящее (свои эхо-пакеты не пищим): личка - DIRECT-паттерном,
    // общий эфир - MESSAGE. Звук - выбранный в настройках.
    if (!restore && from != ownNode)
        HorizonSound::instance().play(to == ownNode ? HorizonSound::DIRECT : HorizonSound::MESSAGE);
}

void HorizonView::restoreMessage(const LogMessage &msg)
{
    char buf[messagePayloadSize + 1];
    size_t n = msg._size < messagePayloadSize ? msg._size : messagePayloadSize;
    memcpy(buf, msg.bytes, n);
    buf[n] = '\0';
    uint32_t t = (uint32_t)msg.time;
    // Корзина личек: выборочного удаления в журнале контроллера нет, старые
    // лички лежат там бессрочно - отсекаем по метке очистки. Каналы льются всегда.
    if (msg.to != 0xFFFFFFFFu && t <= HorizonConfig::instance().dmsClearedAt)
        return;
    // Восстановленные - без непрочитанных
    newMessage(msg.from, msg.to, msg.ch, buf, t, true);
}

void HorizonView::updateChannelConfig(const meshtastic_Channel &ch)
{
    if (ch.index < 0 || ch.index >= (int8_t)c_max_channels)
        return;
    // A channel slot may be reused for a different network without disconnecting.
    // Repeated reports of the same settings must not cancel an active sync.
    const uint8_t general = HorizonConfig::instance().generalCh;
    if (radioChKnown[ch.index] && general < c_max_channels) {
        const auto &old = radioCh[ch.index];
        const auto &a = old.settings;
        const auto &b = ch.settings;
        const bool keyChanged = old.has_settings && ch.has_settings &&
                                (a.psk.size != b.psk.size || b.psk.size > sizeof(b.psk.bytes) ||
                                 memcmp(a.psk.bytes, b.psk.bytes, b.psk.size));
        const bool roleChanged = old.role != ch.role || old.has_settings != ch.has_settings;
        const auto &shared = radioCh[general];
        const bool inherited = radioChKnown[general] && shared.has_settings &&
                               shared.role == meshtastic_Channel_Role_SECONDARY && !shared.settings.psk.size &&
                               (old.role == meshtastic_Channel_Role_PRIMARY || ch.role == meshtastic_Channel_Role_PRIMARY);
        bool identityChanged = roleChanged || keyChanged ||
                               (ch.has_settings && (a.id != b.id || strncmp(a.name, b.name, sizeof(a.name))));
#ifdef meshtastic_ChannelSettings_use_aead_tag
        identityChanged |= old.has_settings && ch.has_settings && a.use_aead != b.use_aead;
#endif
        if ((ch.index == general && identityChanged) || (inherited && (roleChanged || keyChanged)))
            discardRadioCaches();
    }
    radioCh[ch.index] = ch;
    radioChKnown[ch.index] = true;
    syncGroupContacts(); // имя, ID или ключ изменились - сбросить прежние наблюдения

    HorizonChannelInfo &ci = store.channels[ch.index];
    ci.known = true;
    ci.disabled = (ch.role == meshtastic_Channel_Role_DISABLED);
    ci.primary = (ch.role == meshtastic_Channel_Role_PRIMARY);
    if (ch.has_settings) {
        strncpy(ci.name, ch.settings.name, sizeof(ci.name) - 1);
        ci.name[sizeof(ci.name) - 1] = '\0';
        ci.pskLen = ch.settings.psk.size;
        ci.hasKey = ch.settings.psk.size > 0;
    }
    channelsDirty = true;
}

void HorizonView::updateDeviceConfig(const meshtastic_Config_DeviceConfig &cfg)
{
    device = cfg;
    gotDevice = true;
    silenceFirmwareBuzzer(); // сам решит, надо ли (вкус прошивки, раз в загрузку)
}

void HorizonView::updateLoRaConfig(const meshtastic_Config_LoRaConfig &cfg)
{
    lora = cfg;
    gotLoRa = true;
}

void HorizonView::restoreTime()
{
    const auto &rtc = HorizonRtc::instance();
    const uint32_t chip = rtc.present() && !rtc.voltageLow() ? rtc.getEpoch() : 0;
    if (chip >= HzTimeSync::minEpoch) {
        setActTime(chip);
        timeStale = false;
        ILOG_INFO("Horizon: time from RTC %u", (unsigned)chip);
        return;
    }
    auto &config = HorizonConfig::instance();
    config.loadTime();
    if (config.savedEpoch >= HzTimeSync::minEpoch && config.savedEpoch < 4102444800u) {
        // The stored millis() belongs to another boot. It cannot measure
        // time without power or be subtracted from the current uptime.
        setActTime(config.savedEpoch);
        timeStale = true;
        ILOG_INFO("Horizon: time restored %u STALE", (unsigned)config.savedEpoch);
    }
}

void HorizonView::persistTime(bool periodic)
{
    if (actTime <= 1000000) return;
    // Rebase before the fast return, even on a healthy RTC. Otherwise the
    // displayed clock loses 2^32 ms and can overwrite the correct RTC.
    // Move by whole seconds only so fractional ticks are never discarded.
    const uint32_t ms = millis();
    const uint32_t elapsed = uint32_t(ms - actTimeMs) / 1000u;
    actTimeMs += elapsed * 1000u;
    actTime += elapsed;
    const uint32_t now = actTime;
    auto &rtc = HorizonRtc::instance();
    // The running RTC is the primary clock across resets. Only stretch the
    // fallback file interval while a fresh, valid read agrees with the UI.
    const uint32_t chip = periodic && !timeStale ? rtc.getEpoch() : 0;
    const bool inSync = chip && (chip > now ? chip - now : now - chip) <= 1;
    if (inSync && clockBackupValid && ms - lastClockBackupMs < 300000u)
        return;

    clockBackupValid = HorizonConfig::instance().saveTime(now, ms);
    if (clockBackupValid)
        lastClockBackupMs = ms;
    else
        ILOG_ERROR("Horizon: time not persisted");
    if (!timeStale && !inSync && rtc.present())
        rtc.setEpoch(now);
}

void HorizonView::setManualTime(uint32_t epoch)
{
    if (epoch < 1000000)
        return;
    setActTime(epoch);
    timeStale = false;
    persistTime();
    ILOG_INFO("Horizon: manual time %u", (unsigned)epoch);
}

uint32_t HorizonView::getActTime(void) const
{
    if (actTime < 1000000)
        return actTime; // часы не идут - метки нет
    return actTime + (millis() - actTimeMs) / 1000;
}

void HorizonView::setActTime(uint32_t t)
{
    actTime = t;
    actTimeMs = millis();
}

void HorizonView::updateTime(uint32_t timeVal)
{
    // A routine position packet may bootstrap an unset or stale clock.
    // Only explicit manual/master time changes may replace a running clock.
    const uint32_t peer = clockPositionNode;
    clockPositionNode = 0;
    const uint32_t current = getActTime();
    if (current > 1000000 && !timeStale) return;
    time_t local;
    time(&local);
    if (local > 0 && HzTimeSync::inRange(uint64_t(local)) && uint32_t(local) > current)
        timeVal = uint32_t(local);
    if (!HzTimeSync::inRange(timeVal) || timeVal <= current) return;
    setActTime(timeVal);
    if (peer && peer != ownNode && peer != UINT32_MAX) onRadioHeard(peer);
    timeStale = false;
    persistTime();
}

void HorizonView::notifyConnected(const char *info)
{
    (void)info;
    if (connected) return;
    connected = true;
    ILOG_INFO("Horizon: local PacketAPI connected (RF status independent)");
    // MyInfo queues the greeting, even when it precedes this callback.
    // The next task tick drains it only after both events have arrived.
}

void HorizonView::discardRadioCaches(bool networkChanged)
{
    cancelRadioTools();
    contactDiscovery = {};
    walletRecipients.clear();
    walletDiscoveryReplyAt = 0;
    lastWalletDiscoveryMs = 0;
    walletDiscoveryRequested = false;
    // A local reset still owes the same peers a pending withdrawal.
    if (networkChanged) {
        advertisedWallet = false;
        cancelNetworkProbe();
    }
    HzWallet::keyAnnouncement().forgetNetwork();
    walletPresenceGate.forgetNetwork();
    poiRefresh = {};
    poiRx_.clear();
}

void HorizonView::notifyDisconnected(const char *info)
{
    (void)info;
    connected = false;
    lastReportedNode = 0; // ownNode may still refer to the previous radio
    groupContacts.clear();
    discardRadioCaches();
    // После переподключения не считать прежнюю конфигурацию достоверной:
    // подключённое радио может оказаться другим или иметь другой ключ.
    for (bool &known : radioChKnown)
        known = false;
    nodesDirty = true;
    channelsDirty = true;
    ILOG_INFO("Horizon: radio disconnected");
}

void HorizonView::notifyMessagesRestored(void)
{
    if (!store.flushRestoredDossiers())
        ILOG_ERROR("Horizon: restored dossier save failed");
    MeshtasticView::notifyMessagesRestored();
    msgsDirty = true;
}

void HorizonView::notifyResync(bool show)
{
    if (ui && show)
        ui->toast("Синхронизация с узлом...");
}

void HorizonView::notifyReboot(bool show)
{
    cancelRadioTools();
    if (ui && show)
        ui->toast("Узел перезагружается...");
}

void HorizonView::notifyShutdown(void)
{
    cancelRadioTools();
    if (ui)
        ui->toast("Узел выключается...");
}

// ---------------- запросы интерфейса ----------------

const char *HorizonView::nodeLongName(uint32_t nodeNum) const
{
    HzNodeInfo node;
    if (findNode(nodeNum, node) && node.hasUser && node.longName[0])
        return node.longName;
    return "?";
}

const char *HorizonView::nodeShortName(uint32_t nodeNum) const
{
    HzNodeInfo node;
    if (findNode(nodeNum, node) && node.hasUser && node.shortName[0])
        return node.shortName;
    return "?";
}

const char *HorizonView::displayName(uint32_t nodeNum) const
{
    const HorizonDossierInfo *d = store.findDossier(nodeNum);
    if (d && d->callsign[0])
        return d->callsign;
    HzNodeInfo node;
    if (findNode(nodeNum, node) && node.hasUser) {
        if (node.longName[0])
            return node.longName;
        if (node.shortName[0])
            return node.shortName;
    }
    // Узла ещё нет в справочниках: стабильный короткий фолбэк вместо «?».
    static char fb[4][8];
    static uint8_t fi = 0;
    fi = (uint8_t)((fi + 1) & 3);
    snprintf(fb[fi], sizeof(fb[fi]), "!%04X", (unsigned)(nodeNum & 0xFFFF));
    return fb[fi];
}

HzNodeActivity HorizonView::nodeActivity() const
{
    // Mesh snapshots use the OS epoch. Changing game time must not
    // invalidate their last_heard or shift new arrivals by the same offset.
    time_t local;
    time(&local);
    uint32_t ref = local > 1000000 && uint64_t(local) < UINT32_MAX ? uint32_t(local) : getActTime();
    if (ref <= 1000000 || ref == UINT32_MAX) ref = 0;
    return {ref, HzNodeActivity::lastOnlineSecond};
}

uint32_t HorizonView::onlineCount(void) const
{
    uint32_t n = 0;
    const auto activity = nodeActivity();
    forEachNode([&](const HzNodeInfo &node) {
        if (node.id != ownNode && activity.online(node.lastHeard))
            n++;
    });
    return n;
}

uint32_t HorizonView::nodeCount(void) const
{
    return nodeSource ? (uint32_t)nodeSource->nodeCount() : 0;
}

const meshtastic_Channel *HorizonView::radioChannel(uint8_t idx) const
{
    if (idx >= c_max_channels || !radioChKnown[idx])
        return nullptr;
    return &radioCh[idx];
}

const char *HorizonView::channelLabel(uint8_t idx) const
{
    static char buf[24];
    const meshtastic_Channel *ch = radioChannel(idx);
    if (ch && ch->has_settings && ch->settings.name[0])
        return ch->settings.name;
    snprintf(buf, sizeof(buf), "Канал %u", idx);
    return buf;
}

bool HorizonView::channelIsLocked(uint8_t idx) const
{
    if (idx >= c_max_channels)
        return false;
    return store.channels[idx].known && store.channels[idx].hasKey;
}

bool HorizonView::takeNodesDirty(void)
{
    bool v = nodesDirty;
    nodesDirty = false;
    return v;
}

bool HorizonView::takeMsgsDirty(void)
{
    bool v = msgsDirty;
    msgsDirty = false;
    return v;
}

bool HorizonView::takeChannelsDirty(void)
{
    bool v = channelsDirty;
    channelsDirty = false;
    return v;
}

uint8_t HorizonView::nodeChannel(uint32_t nodeNum) const
{
    HzNodeInfo node;
    return findNode(nodeNum, node) ? node.channel : 0;
}

uint8_t HorizonView::nodeHopLimit(uint32_t nodeNum) const
{
    uint8_t hop = gotLoRa ? (uint8_t)lora.hop_limit : 3;
    if (hop == 0)
        hop = 3;
    HzNodeInfo node;
    if (findNode(nodeNum, node) && node.hopsAway >= 0) {
        uint8_t need = (uint8_t)node.hopsAway + 1;
        if (need < hop)
            return need;
    }
    return hop;
}

// ---------------- действия ----------------

namespace {
// Обрезать до 230 байт по границе UTF-8 (лимит текстового пакета).
void truncate230(std::string &s)
{
    if (s.size() > 230) {
        size_t n = 230;
        while (n > 0 && (s[n] & 0xC0) == 0x80)
            n--;
        s.resize(n);
    }
}
} // namespace

HzTxResult HorizonView::sendChannelRaw(uint8_t ch, const char *text, bool track)
{
    if (!text || !*text)
        return HzTxResult::Rejected;
    std::string s = text;
    truncate230(s);
    uint8_t hop = gotLoRa ? (uint8_t)lora.hop_limit : 3;
    if (hop == 0)
        hop = 3;
    const uint32_t reqId = track ? requests.addRequest(ch, ResponseHandler::TextMessageRequest, nullptr, nullptr) : 0;
    HzTxResult result = radioTx->sendChannelText({ch, hop, getActTime(), reqId}, s.c_str());
    if (reqId && result == HzTxResult::Rejected)
        requests.removeRequest(reqId);
    return result;
}

void HorizonView::sendChannelMessage(uint8_t ch, const char *text)
{
    if (!text || !*text)
        return;
    if (!radioConnected() && ui)
        ui->toast(HZ_NO_LINK);
    HzTxResult result = sendChannelRaw(ch, text);
    std::string s = text;
    truncate230(s);
    // Широковещание не подтверждает доставку. Ошибку ставим только когда
    // бэкенд явно отклонил отправку; Unknown сохраняет прежнее поведение.
    uint8_t st = result == HzTxResult::Rejected ? kHzSendFailed : kHzSendOk;
    store.addMessage(ownNode, 0xFFFFFFFFu, ch, getActTime(), s.c_str(), false, st);
    msgsDirty = true;
}

void HorizonView::flushDossierBeacon(uint32_t nowMs)
{
    if (!dossierBeaconGate.due(nowMs, kBeaconMinIntervalMs) || HzWallet::queuePressure().defer(nowMs))
        return;
    if (!radioConnected() || !radioTx)
        return; // сохранить pending до появления рабочего PacketAPI/радио

    HorizonConfig &cfg = HorizonConfig::instance();
    // Portable profile replacement cannot change a character's stable keys.
    const auto rankId = HorizonProfileRuntime::characterRankKey();
    const auto groupId = HorizonProfileRuntime::characterGroupKey();
    const uint32_t ep = (!timeStale && getActTime() > 1000000) ? getActTime() : 0;
    char buf[HzDossierIdentity::kPayloadMax + 1] = {};
    if (!HzDossierIdentity::encode(buf, sizeof(buf), rankId.c_str(), groupId.c_str(), ep, cfg.callsign)) {
        dossierBeaconGate.noteAttempt(nowMs, false);
        ILOG_ERROR("Horizon: cannot encode dossier for radio");
        return;
    }
    ILOG_INFO("Horizon: announce stable dossier rank=%s group=%s", rankId.c_str(), groupId.c_str());
    // A single-shot profile beacon needs neither an implicit ACK nor a
    // UI request slot. MeshService assigns a fresh packet ID for zero.
    const HzTxResult result = sendChannelRaw(cfg.generalCh, buf, false);
    const bool accepted = result != HzTxResult::Rejected;
    dossierBeaconGate.noteAttempt(nowMs, accepted);
    if (result == HzTxResult::Queued) contactDiscovery.covered();
    if (!accepted)
        ILOG_WARN("Horizon: dossier beacon rejected; retry after rate limit");
}

void HorizonView::announceDossier(bool includeWallet)
{
    if (ownNode == 0)
        return; // my_info ещё не приходил - радио молчит, слать некуда
    dossierBeaconGate.request();
    // Первая попытка в этой загрузке не блокируется тем же ограничителем,
    // который предназначен только для повторных/частых объявлений.
    flushDossierBeacon(millis());
    if (includeWallet)
        announceWalletPresence();
}

void HorizonView::broadcastTimeSync(void)
{
    if (!radioConnected()) {
        if (ui)
            ui->toast(HZ_NO_LINK);
        return;
    }
    uint32_t ep = getActTime();
    if (ep < 1000000 || timeStale) {
        if (ui)
            ui->toast("Сначала установите время");
        return;
    }
    uint8_t hop = gotLoRa ? (uint8_t)lora.hop_limit : 3;
    if (hop == 0)
        hop = 3;
    HorizonConfig &cfg = HorizonConfig::instance();
    if (radioTx->broadcastTime(cfg.generalCh, hop, ep)) {
        if (ui)
            ui->toast("Время разослано");
    } else if (ui) {
        ui->toast(HZ_NO_LINK);
    }
    ILOG_INFO("Horizon: time sync broadcast %u", (unsigned)ep);
}

bool HorizonView::handleTimeSync(const meshtastic_MeshPacket &p)
{
    bool authenticated = false;
#ifdef HORIZON_ENABLE_MESHTASTIC_AUTH_CONTEXT
    // Router attaches the key that passed authenticated PKI decryption.
    // Unicast PKI payloads do not carry a second XEdDSA frame signature.
    // Require that exact decrypt key to match the verified node identity.
    if (p.pki_encrypted && p.public_key.size == 32 && nodeDB)
        authenticated = nodeDB->isVerifiedSignerForKey(p.from, p.public_key.bytes);
#endif
    return GmMeshtasticRx::privatePayload(*this, p, authenticated);
}

namespace {
constexpr uint32_t kWalletProbeTimeoutMs = HzWallet::Flights::probeBudget;
constexpr uint32_t kWalletProbeRetryMs = 10000;
constexpr uint32_t kWalletKeyRetryMs = kWalletProbeTimeoutMs / 2;
constexpr uint32_t kWalletKeyCheckMs = 1000;
constexpr uint32_t kWalletQueueBackoffMs = 5000;
// Non-secret correlation hint only. Never log the body, amount, PIN or key.
unsigned walletTrace(const HzWallet::TxId &id)
{
    return (unsigned)HzWallet::wireCrc(id.bytes, sizeof(id.bytes));
}
}

bool HorizonView::walletPeerVerified(uint32_t peer) const
{
#ifdef HORIZON_ENABLE_MESHTASTIC_AUTH_CONTEXT
    meshtastic_NodeInfoLite_public_key_t key{};
    return nodeDB && nodeDB->copyPublicKeyAuthoritative(peer, key) && key.size == 32 &&
           nodeDB->isVerifiedSignerForKey(peer, key.bytes);
#else
    (void)peer;
    return false;
#endif
}

void HorizonView::requestWalletKey(uint32_t peer, uint8_t channel, uint32_t now, bool probing)
{
    if (probing) {
        // Keep checking NodeDB even while the radio is busy. Only two
        // accepted requests fit this reservation. Never extend it for HZKQ.
        walletRequest.waitingKey = true;
        walletRequest.checkIntervalMs = kWalletKeyCheckMs;
        const bool defer = HzWallet::queuePressure().defer(now);
        walletRequest.busy = defer || !walletRequest.keyQueries;
        if (walletRequest.aired || defer || now - walletRequest.startedMs >= kWalletProbeTimeoutMs ||
            walletRequest.keyQueries >= 2 ||
            (walletRequest.keyQueries && now - walletRequest.lastQueryMs < kWalletKeyRetryMs)) return;
    }
    if (!radioTx || !peer || peer == ownNode || peer == UINT32_MAX || channel >= c_max_channels ||
        now - lastWalletKeyQueryMs < walletKeyQueryWaitMs) return;
    // The other end must also know OUR signer to authenticate the PROBE.
    if (probing) HzWallet::keyAnnouncement().requestProbe(channel);
    else HzWallet::keyAnnouncement().request(channel);
    uint8_t query[HzWallet::kKeyQuerySize]{};
    HzWallet::encodeKeyQuery(query, peer);
    const bool queued = radioTx->broadcastPrivatePayload(channel, nodeHopLimit(peer), query, sizeof(query));
    lastWalletKeyQueryMs = now;
    walletKeyQueryWaitMs = queued ? kWalletProbeRetryMs : kWalletQueueBackoffMs;
    if (probing && queued) {
        ++walletRequest.keyQueries;
        walletRequest.lastQueryMs = now;
        walletRequest.busy = false;
    }
    ILOG_INFO("HZKEY request t=%u queued=%u", (unsigned)now, (unsigned)queued);
}

const char *HorizonView::walletProbeStatus() const
{
    if (!walletRequest.peer) return nullptr;
    if (walletRequest.aired) return "Проверяем доступность получателя…";
    if (walletRequest.busy) return "Радио занято. Проверка будет повторена";
    if (walletRequest.waitingKey) return "Проверяем ключ получателя…";
    return "Ожидаем отправки запроса по радио…";
}

bool HorizonView::queueWalletPacket(const HzWallet::WirePacket &packet, uint8_t channel)
{
    const bool probing = HzWallet::Flights::probing(packet.type);
    if (probing) {
        walletRequest.lastCheckMs = millis();
        walletRequest.checkIntervalMs = kWalletProbeRetryMs;
    }
    if (HzWallet::flights().pending(packet)) {
        ILOG_INFO("HZRAD coalesced t=%u tag=%08x type=%u", (unsigned)millis(),
                  walletTrace(packet.id), (unsigned)packet.type);
        return true; // Already owned by the reliable transport. No new send or ledger mutation.
    }
    uint8_t bytes[HzWallet::kMaxWireBytes] = {};
    size_t used = 0;
    if (!walletPeerVerified(packet.receiver)) {
        const uint32_t now = millis();
        requestWalletKey(packet.receiver, channel, now, probing);
        walletRetryWindow.attempted(packet, now, false);
        return false;
    }
    if (probing) {
        walletRequest.waitingKey = false;
        walletRequest.busy = HzWallet::queuePressure().defer(millis());
        if (walletRequest.busy) {
            walletRequest.checkIntervalMs = kWalletKeyCheckMs;
            return false;
        }
        if (walletRequest.aired) HzWallet::keyAnnouncement().requestProbe(channel);
    }
    const bool queued = radioTx && HzWallet::encodeWire(packet, bytes, sizeof(bytes), used) &&
           radioTx->sendPrivatePayload(packet.receiver, channel, nodeHopLimit(packet.receiver), bytes, used) ==
               HzTxResult::Queued;
    const uint32_t now = millis();
    if (probing && !queued) {
        walletRequest.busy = true;
        walletRequest.checkIntervalMs = kWalletQueueBackoffMs;
    }
    walletRetryWindow.attempted(packet, now, queued);
    ILOG_INFO("HZWP tx t=%u tag=%08x type=%u queued=%u", (unsigned)now,
              walletTrace(packet.id), (unsigned)packet.type, (unsigned)queued);
    return queued;
}

const char *HorizonView::requestWalletTransfer(uint32_t peer, uint64_t amount, const char *pin,
                                              const HzWallet::Comment &comment, bool &accepted)
{
    accepted = false;
    const auto &cfg = HorizonConfig::instance();
    if (!cfg.walletEnabled || !radioConnected() || !radioTx) return "Кошелёк или радиосвязь недоступны";
    if (!peer || peer == ownNode || peer == UINT32_MAX || !amount || amount > HzWallet::kMaxBalance)
        return "Проверьте получателя и сумму";
    if (!HzWallet::validComment(comment)) return "Некорректный комментарий";
    if (walletRequest.peer) return "Проверка получателя уже выполняется";
    const uint32_t nowMs = millis();
    if (HzWallet::queuePressure().defer(nowMs))
        return "Очередь радио занята. Повторите позже";
    switch (walletPinGate.verify(pin, cfg.userPin, cfg.masterPin, nowMs)) {
    case HzWallet::PinDecision::Required: return "Необходимо установить пинкод для подтверждений транзакции";
    case HzWallet::PinDecision::Locked: return "Слишком много попыток. Подождите 30 секунд";
    case HzWallet::PinDecision::Invalid: return "Неверный PIN";
    case HzWallet::PinDecision::Accepted: break;
    }
    auto &wallet = HzWallet::runtime();
    const auto status = wallet.openRadio(ownNode);
    if (status == HzWallet::BootResult::PendingRadioIdentity)
        return "Изменился номер узла. Завершите переводы с прежним номером";
    if (status != HzWallet::BootResult::Ready) return "Хранилище кошелька недоступно";
    if (peer == wallet.ledger().state().owner) return "Проверьте получателя и сумму";
    // A second tap after PROBE completion must not reserve the same payment
    // while the first one is awaiting a receipt, including after a reboot.
    const auto &state = wallet.ledger().state();
    for (const auto &entry : state.entries) {
        if (entry.phase != HzWallet::Phase::Empty && !HzWallet::terminal(entry.phase) &&
            entry.sender == state.owner && entry.receiver == peer &&
            entry.amount == amount && entry.comment == comment)
            return "Такой перевод уже ожидает подтверждения";
    }
    if (amount > wallet.ledger().available()) return "Недостаточно средств";

    HzWallet::WirePacket probe{};
    probe.type = comment[0] ? HzWallet::Message::ProbeWithComment : HzWallet::Message::Probe;
    probe.sender = ownNode;
    probe.receiver = peer;
    probe.economy = wallet.ledger().state().economy;
#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
    esp_fill_random(probe.id.bytes, sizeof(probe.id.bytes));
#endif
    const auto reserved = wallet.reserveProbe(probe.id, peer, amount, comment);
    if (reserved != HzWallet::Result::Ok) return "Не удалось зарезервировать перевод";
    const uint32_t reservedAt = millis();
    walletRequest = {probe.id, peer, amount, reservedAt, reservedAt, comment};
    HzWallet::flights().open(probe.id, peer, reservedAt);
    // The durable reservation is active even if the first probe cannot be queued.
    accepted = true;
    queueWalletPacket(probe, cfg.generalCh);
    return walletProbeStatus();
}

void HorizonView::cancelNetworkProbe()
{
    // Only an unconfirmed PROBE belongs to the previous network. Never
    // release funds for PREPARE or COMMIT on a channel change.
    if (!walletRequest.peer) return;
    HzWallet::flights().close(walletRequest.id);
    HzWallet::keyAnnouncement().cancelProbe();
    walletRequest = {};
    const auto result = HzWallet::runtime().cancelProbes();
    if (ui) ui->toast(result == HzWallet::Result::Ok ? "Сеть изменилась. Проверка получателя отменена"
                                                     : "Не удалось сохранить отмену перевода");
}

const char *HorizonView::walletCallsign(uint32_t node) const
{
    const auto &ledger = HzWallet::runtime().ledger();
    if (node && (node == ownNode || (ledger.ready() && node == ledger.state().owner)))
        return HorizonConfig::instance().callsign;
    const auto *dossier = store.findDossier(node);
    return dossier ? dossier->callsign : "";
}

bool HorizonView::isWalletRecipient(uint32_t node) const
{
    const auto &ledger = HzWallet::runtime().ledger();
    return ledger.ready() && node && node != ownNode && node != ledger.state().owner &&
           walletRecipients.contains(node, ledger.state().economy, millis());
}

std::vector<uint32_t> HorizonView::walletRecipientNodes(void) const
{
    std::vector<uint32_t> nodes;
    const auto &ledger = HzWallet::runtime().ledger();
    if (ledger.ready()) {
        walletRecipients.visit(ledger.state().economy, millis(), [&](uint32_t node) {
            if (node != ownNode && node != ledger.state().owner)
                nodes.push_back(node);
        });
    }
    return nodes;
}

void HorizonView::announceWalletPresence(bool discover)
{
    const uint32_t now = millis();
    if (discover && lastWalletDiscoveryMs && now - lastWalletDiscoveryMs < 30000) return;
    walletDiscoveryRequested |= discover;
    if (discover)
        walletPresenceGate.requestForNetwork();
    else
        walletPresenceGate.request();
    flushWalletPresence(now);
}

void HorizonView::flushWalletPresence(uint32_t nowMs)
{
    if (!walletPresenceGate.due(nowMs, kBeaconMinIntervalMs) ||
        !ownNode || !radioTx || !radioConnected() || HzWallet::queuePressure().defer(nowMs))
        return;
    const auto &cfg = HorizonConfig::instance();
    auto &wallet = HzWallet::runtime();
    const bool ready = cfg.walletEnabled && cfg.walletAcceptPayments &&
                       wallet.openRadio(ownNode) == HzWallet::BootResult::Ready;
    if (!ready && !advertisedWallet && !walletDiscoveryRequested) {
        walletPresenceGate.noteAttempt(nowMs, true);
        return;
    }
    uint8_t bytes[HzWallet::kPresenceWireSize]{};
    HzWallet::encodePresence(bytes, ready ? wallet.ledger().state().economy : 0, walletDiscoveryRequested);
    const uint8_t hopLimit = gotLoRa && lora.hop_limit ? lora.hop_limit : 3;
    const bool accepted = radioTx->broadcastPrivatePayload(cfg.generalCh, hopLimit, bytes, sizeof(bytes));
    walletPresenceGate.noteAttempt(nowMs, accepted);
    if (accepted) {
        ++horizonActivity().presenceAccepted;
        // A presence broadcast already answers any discovery received
        // before it. A rejected packet must leave the delayed reply intact.
        walletDiscoveryReplyAt = 0;
        advertisedWallet = ready;
        if (walletDiscoveryRequested) lastWalletDiscoveryMs = nowMs ? nowMs : 1;
        walletDiscoveryRequested = false;
    }
}

bool HorizonView::onRadioPrivatePayload(const HzRxPrivatePayload &payload)
{
    if (handleContactDiscovery(payload)) return true;
    if (handleTimeSyncPayload(payload.from, payload.bytes, payload.size)) return true;
    uint64_t economy = 0;
    bool discovery = false;
    if (payload.to == UINT32_MAX && HzWallet::isKeyQuery(payload.bytes, payload.size, ownNode)) {
        const auto &cfg = HorizonConfig::instance();
        if (cfg.walletEnabled && payload.channel == cfg.generalCh && payload.channel < c_max_channels &&
            payload.from && payload.from != ownNode && payload.from != UINT32_MAX)
            HzWallet::keyAnnouncement().request(payload.channel);
        return true;
    }
    if (payload.to == UINT32_MAX && HzWallet::decodePresence(payload.bytes, payload.size, economy, discovery)) {
        // Discovery is advisory. Transfers still require an authenticated PROBE reply.
        if (payload.from && payload.from != ownNode && payload.from != UINT32_MAX &&
            payload.channel == HorizonConfig::instance().generalCh) {
            walletRecipients.observe(payload.from, economy, millis());
            if (discovery && ownNode && !walletDiscoveryReplyAt &&
                HorizonConfig::instance().walletEnabled && HorizonConfig::instance().walletAcceptPayments) {
                // Spread answers out to ease contention when many wallets hear the request.
                const uint32_t delay = 1000 + ((ownNode ^ (ownNode >> 16)) % 5000);
                walletDiscoveryReplyAt = (millis() + delay) | 1u;
            }
        }
        return true;
    }
    if (!HorizonConfig::instance().walletEnabled || !payload.authenticated ||
        payload.to != ownNode || payload.from == ownNode || !payload.from) return false;
    return handleWalletPayload(payload);
}

bool HorizonView::handleWalletPayload(const HzRxPrivatePayload &payload)
{
    HzWallet::WirePacket packet{};
    if (!HzWallet::decodeWire(payload.bytes, payload.size, packet)) return false;
    ILOG_INFO("HZWP rx t=%u tag=%08x type=%u", (unsigned)millis(),
              walletTrace(packet.id), (unsigned)packet.type);
    const auto &walletConfig = HorizonConfig::instance();
    const uint32_t processingStart = millis();
    const HzWallet::BootResult boot = HzWallet::runtime().openRadio(ownNode);
    if (boot != HzWallet::BootResult::Ready) {
        ILOG_WARN("Horizon wallet: reject packet; ledger boot state=%u", (unsigned)boot);
        return true;
    }

    if (packet.type == HzWallet::Message::ProbeReply || packet.type == HzWallet::Message::ProbeWithCommentReply) {
        const auto window = HzWallet::flights().probe();
        const uint32_t nowMs = millis();
        const char *reason = nullptr;
        if (packet.economy != HzWallet::runtime().ledger().state().economy) reason = "economy";
        else if (!HzWallet::matchesProbeReply(packet, walletRequest.id, walletRequest.peer, ownNode,
                                               payload.from, walletRequest.comment[0] != 0) ||
                 !window.matches(packet.id, payload.from)) reason = "mismatch";
        else if (window.expired(nowMs)) reason = "late";
        else if (!window.aired) reason = "no_tx";
        if (reason) {
            ILOG_WARN("HZPROBE ignored t=%u tag=%08x reason=%s", (unsigned)nowMs, walletTrace(packet.id), reason);
            return true;
        }
        const WalletRequest request = walletRequest;
        HzWallet::flights().close(request.id);
        HzWallet::keyAnnouncement().cancelProbe();
        walletRequest = {};
        const auto result = HzWallet::runtime().confirmProbe(request.id);
        if (result != HzWallet::Result::Ok) {
            if (ui) ui->toast("Не удалось подтвердить резерв перевода (%u)", (unsigned)result);
            return true;
        }
        const HzWallet::WirePacket prepare{HzWallet::Message::Prepare, request.id, ownNode,
                                           request.peer, request.amount, packet.economy, request.comment};
        const bool queued = queueWalletPacket(prepare, walletConfig.generalCh);
        if (ui) ui->toast(queued ? "Перевод ожидает подтверждения" : "Радио занято. Резерв сохранён");
        return true;
    }

    const auto &ledger = HzWallet::runtime().ledger();
    const uint64_t previousBalance = ledger.state().balance;
    const uint32_t now = getActTime();
    const uint32_t completedAt = !timeUncertain() && now > 1000000 ? now : 0;
    HzWallet::ProtocolReply reply{};
    const HzWallet::ProtocolResult result =
        HzWallet::runtime().protocol().receive(packet, payload.from, ownNode, reply,
                                               walletConfig.walletAcceptPayments, completedAt);
    if (ui && walletConfig.walletNotifications && result == HzWallet::ProtocolResult::Handled &&
        ledger.state().balance != previousBalance) {
        const bool received = ledger.state().balance > previousBalance;
        char amount[21];
        ui->toast(received ? "Получено %s %s" : "Переведено %s %s",
                  HzWallet::decimalText(packet.amount, amount), walletConfig.currencyFor(packet.amount));
    }
    ILOG_INFO("HZWP ledger t=%u tag=%08x result=%u reply=%u", (unsigned)millis(), walletTrace(packet.id),
              (unsigned)result, (unsigned)reply.send);
    ILOG_INFO("HZLEDGER t=%u tag=%08x type=%u ms=%u change=%s", (unsigned)millis(), walletTrace(packet.id),
              (unsigned)packet.type, (unsigned)(millis() - processingStart),
              ledger.state().balance == previousBalance ? "none" : ledger.state().balance > previousBalance ? "credit" : "debit");
    (void)processingStart;
    if (reply.send) {
        const uint8_t channel = payload.channel < c_max_channels ? (uint8_t)payload.channel : walletConfig.generalCh;
        if (!queueWalletPacket(reply.packet, channel))
            ILOG_WARN("Horizon wallet: response not queued");
    }
    return true; // valid PKI wallet packet consumed even when a response cannot be queued
}

void HorizonView::walletRecoverTick(uint32_t nowMs)
{
    if (walletRequest.peer) {
        const auto &cfg = HorizonConfig::instance();
        const auto window = HzWallet::flights().probe();
        const uint32_t current = millis(); // The tick timestamp may precede a just-started TX.
        const bool active = window.matches(walletRequest.id, walletRequest.peer);
        if (active && window.aired && !walletRequest.aired) {
            walletRequest.aired = true;
            ILOG_INFO("HZPROBE air t=%u tag=%08x wait=%u", (unsigned)window.since,
                      walletTrace(walletRequest.id), (unsigned)(window.since - walletRequest.startedMs));
            if (ui) ui->toast("Проверяем доступность получателя…");
        }
        if (!cfg.walletEnabled || !active || current - window.since >= kWalletProbeTimeoutMs) {
            HzWallet::flights().close(walletRequest.id);
            HzWallet::keyAnnouncement().cancelProbe();
            ILOG_WARN("HZPROBE timeout t=%u tag=%08x aired=%u", (unsigned)current,
                      walletTrace(walletRequest.id), (unsigned)walletRequest.aired);
            const auto result = HzWallet::runtime().cancelProbes();
            const bool missingKey = walletRequest.waitingKey && walletRequest.keyQueries;
            const bool sent = walletRequest.aired;
            walletRequest = {};
            if (ui) {
                if (result != HzWallet::Result::Ok) ui->toast("Не удалось сохранить отмену перевода");
                else if (missingKey) ui->toast("Ключ получателя не подтверждён. Перевод отменён");
                else if (!sent) ui->toast("Радио занято. Перевод отменён");
                else ui->toast("Нет ответа за время проверки. Резерв снят");
            }
        } else if (radioConnected() && current - walletRequest.lastCheckMs >= walletRequest.checkIntervalMs) {
            HzWallet::WirePacket probe{};
            probe.type = walletRequest.comment[0] ? HzWallet::Message::ProbeWithComment : HzWallet::Message::Probe;
            probe.id = walletRequest.id;
            probe.sender = ownNode;
            probe.receiver = walletRequest.peer;
            probe.economy = HzWallet::runtime().ledger().state().economy;
            queueWalletPacket(probe, cfg.generalCh);
        }
    }
    if ((lastWalletRetryMs && nowMs - lastWalletRetryMs < 5000) ||
        !radioTx || !ownNode || !radioConnected() || !HorizonConfig::instance().walletEnabled) return;
    lastWalletRetryMs = nowMs;
    auto &wallet = HzWallet::runtime();
    const auto &ledger = wallet.ledger();
    if (ledger.ready() && ledger.state().activeRadioNode() == ownNode && !ledger.hasPendingTransfers())
        return;
    if (wallet.openRadio(ownNode) != HzWallet::BootResult::Ready) return;
    HzWallet::WirePacket packet{};
    const uint32_t retryNow = millis();
    if (!wallet.protocol().nextRetryPacket(walletRetryCursor, ownNode, packet,
            [this, retryNow](const HzWallet::WirePacket &p) {
                if (p.type == HzWallet::Message::Prepare && HzWallet::queuePressure().defer(retryNow))
                    return false;
                return walletRetryWindow.due(p, retryNow) && !HzWallet::flights().pending(p);
            })) return;
    if (!queueWalletPacket(packet, HorizonConfig::instance().generalCh))
        ILOG_WARN("Horizon wallet: retry not queued");
}

bool HorizonView::handleTimeSyncPayload(uint32_t from, const uint8_t *payload, size_t len)
{
    uint32_t ep = 0;
    if (!HzTimeSync::decode(payload, len, ep))
        return false;
    if (from == ownNode)
        return true; // своё эхо (релей вернул) - часы уже такие
    if (!HzTimeSync::inRange(ep)) {
        ILOG_INFO("Horizon: time sync out of range %u", (unsigned)ep);
        return true;
    }
    // Явная команда мастера - применяем всегда, в т.ч. назад (отмотка игры).
    setManualTime(ep);
    if (ui) {
        char db[16], tb[16];
        HorizonUI::fmtDate(ep, db, sizeof(db));
        HorizonUI::fmtTime(ep, tb, sizeof(tb));
        ui->toast("Время: %s %s (%.32s)", db, tb, displayName(from));
    }
    ILOG_INFO("Horizon: time sync applied %u from 0x%08x", (unsigned)ep, (unsigned)from);
    return true;
}

bool HorizonView::contactChannelReady(uint8_t ch) const
{
    const auto *channel = ch < c_max_channels ? radioChannel(ch) : nullptr;
    return channel && channel->has_settings && channel->role != meshtastic_Channel_Role_DISABLED;
}

bool HorizonView::sendContactFrame(uint8_t ch, bool request)
{
    uint8_t bytes[HzContactDiscovery::capacity];
    const auto rank = HorizonProfileRuntime::characterRankKey();
    const auto group = HorizonProfileRuntime::characterGroupKey();
    const size_t n = HzContactDiscovery::encode(bytes, request, rank.c_str(), group.c_str(),
                                                 HorizonConfig::instance().callsign);
    const uint8_t hop = gotLoRa && lora.hop_limit ? lora.hop_limit : 3;
    return n && radioTx->broadcastPrivatePayload(ch, hop, bytes, n);
}

const char *HorizonView::requestContactRefresh()
{
    if (!radioConnected() || !radioTx || !ownNode || ownNode == UINT32_MAX) return HZ_NO_LINK;
    const auto ch = HorizonConfig::instance().generalCh;
    if (!contactChannelReady(ch)) return "Общий канал недоступен";
    if (gotLoRa && (!lora.tx_enabled || !lora.region)) return "Передача отключена";
    const uint32_t now = millis();
    if (contactDiscovery.cooling(now)) return "Повторите поиск позже";
    if (HzWallet::queuePressure().defer(now)) return "Радио занято";
    const bool accepted = sendContactFrame(ch, true);
    contactDiscovery.requestResult(now, ch, accepted);
    return accepted ? nullptr : "Запрос не отправлен";
}

bool HorizonView::handleContactDiscovery(const HzRxPrivatePayload &payload)
{
    if (!HzContactDiscovery::matches(payload.bytes, payload.size)) return false;
    const uint8_t ch = HorizonConfig::instance().generalCh;
    if (payload.to != UINT32_MAX || !payload.from || payload.from == UINT32_MAX || payload.from == ownNode ||
        payload.channel != ch || !radioConnected() || !contactChannelReady(ch)) return true;

    const bool request = payload.bytes[3] == 'Q';
    const uint32_t now = millis();
    if (!request && !contactDiscovery.listening(now, ch)) return true;
    HzDossierIdentity::Beacon beacon;
    if (!HzContactDiscovery::decode(payload.bytes, payload.size, beacon)) return true;
    // Do not feed responses back into the ordinary greeting or time-sync logic.
    recordLiveContact(payload.from, ch, beacon);
    if (request && (!gotLoRa || (lora.tx_enabled && lora.region)) && !contactDiscovery.awaitingReply(now, ch))
        contactDiscovery.schedule(now, ch, ownNode, payload.from, onlineCount());
    return true;
}

void HorizonView::contactDiscoveryTick(uint32_t nowMs)
{
    const auto ch = HorizonConfig::instance().generalCh;
    if (!contactDiscovery.due(nowMs, ch)) return;
    if (!radioConnected() || !radioTx || !contactChannelReady(ch)) {
        contactDiscovery = {};
        return;
    }
    if (HzWallet::queuePressure().defer(nowMs)) return;
    // One attempt per batch. A blocked radio must not acquire an unbounded retry queue.
    if (gotLoRa && (!lora.tx_enabled || !lora.region)) {
        contactDiscovery.covered();
        return;
    }
    contactDiscovery.attempted(nowMs);
    sendContactFrame(ch, false);
}

void HorizonView::recordLiveContact(uint32_t from, uint8_t channel, const HzDossierIdentity::Beacon &beacon)
{
    nodesDirty = true; // a callsign can arrive before the full radio record
    store.upsertDossierStable(from, beacon.callsign, beacon.rankId, beacon.groupId, getActTime(), false);
    // A live dossier may be the first message from a new panel. Do not
    // wait for NodeInfo. Preserve an existing name, channel and radio keys.
    HzRxNodeUpdate arrival;
    arrival.node = from;
    arrival.channel = channel;
    arrival.mode = HzNodeUpdateMode::NoUserSnapshot;
    arrival.onlyIfMissing = true;
    onRadioNode(arrival);
}

void HorizonView::handleDossierBeacon(uint32_t from, uint8_t channel, const char *msg, bool canReply)
{
    if (!from || from == UINT32_MAX || from == ownNode || !msg)
        return;

    HzDossierIdentity::Beacon beacon;
    if (!HzDossierIdentity::decode(msg, beacon))
        return;

    // Historical records cannot synchronize the clock or trigger a reply.
    // Avoid a second directory lookup and a serial log line per replay.
    if (!canReply) {
        store.upsertDossierStable(from, beacon.callsign, beacon.rankId, beacon.groupId, getActTime(), true);
        return;
    }
    const bool known = store.findDossier(from) != nullptr;
    const uint32_t current = getActTime();
    if (HzTimeSync::inRange(beacon.epoch) && beacon.epoch > current &&
        (current <= 1000000 || timeStale)) {
        setActTime(beacon.epoch);
        timeStale = false;
        persistTime();
    }
    recordLiveContact(from, channel, beacon);
    ILOG_DEBUG("Horizon: stable dossier %08x rankKey=%s groupKey=%s restored=0",
               (unsigned)from, beacon.rankId, beacon.groupId);
    const uint32_t mine = getActTime();
    const bool iHaveTime = mine > 1000000 && !timeStale;
    const bool peerNeedsTime = beacon.epoch <= 1000000 ||
                               (iHaveTime && beacon.epoch < mine && (mine - beacon.epoch) > 300);
    // A known peer correcting its clock only needs the timestamp in the
    // dossier. The independent 15-minute wallet beacon stays on schedule.
    if (!known || (iHaveTime && peerNeedsTime))
        announceDossier(!known);
}

// ---------------- карта: точки ----------------

bool HorizonView::mapAllocId(char *out, size_t cap)
{
    // Свой номер - из радио, запасной - персист из конфига (до линка).
    uint32_t node = ownNode ? ownNode : HorizonConfig::instance().meshNode;
    if (!node || !out || cap < 16)
        return false;
    HorizonConfig &cfg = HorizonConfig::instance();
    for (size_t i = 0; i <= GmMapStore::kMaxRemovals+GmMapStore::kMaxShared+GmMapStore::kMaxPriv; i++) {
        cfg.poiSeq++;
        if (cfg.poiSeq == 0)
            cfg.poiSeq = 1; // 0 не выдаём (оборот u16)
        snprintf(out, cap, "%u-%u", (unsigned)node, (unsigned)cfg.poiSeq);
        // Счётчик мог сброситься (вайп конфига) - занятые ID пропускаем.
        if (!mapStore.find(out) && !mapStore.reserved(out)) {
            if (!cfg.save()) {
                out[0] = 0;
                return false;
            }
            return true;
        }
    }
    return false; // всё занято (не должно случиться: пулы маленькие)
}

uint32_t HorizonView::mapScope(uint8_t ch) const
{
    // Local namespace for a public channel, never sent or used for authorization.
    // The slot is checked separately. Do not copy any radio secrets to CSV.
    if (ch>=c_max_channels || !radioChKnown[ch] || !radioCh[ch].has_settings) return 0;
    const auto &s=radioCh[ch].settings;
    uint32_t scope=s.id;
    for (size_t i=0;i<sizeof(s.name) && s.name[i];++i)
        scope=(scope ^ uint8_t(s.name[i]))*16777619u;
#ifdef HORIZON_MAP_CHANNEL_DIGEST
    // A slot/name may be reused with a different key. Store only a local
    // namespace discriminator, never the key or its full digest.
    const auto *key=&s.psk;
    if (!key->size && radioCh[ch].role==meshtastic_Channel_Role_SECONDARY) {
        for (unsigned i=0;i<c_max_channels;++i)
            if (radioChKnown[i] && radioCh[i].has_settings && radioCh[i].role==meshtastic_Channel_Role_PRIMARY) {
                key=&radioCh[i].settings.psk;
                break;
            }
    }
    if (key->size && key->size<=sizeof(key->bytes)) {
        uint8_t digest[32];
        if (mbedtls_sha256(key->bytes,key->size,digest,0)==0)
            for (unsigned i=0;i<4;++i) scope=(scope^digest[i])*16777619u;
    }
#endif
    return scope;
}

bool HorizonView::mapChannelReady(uint8_t ch) const
{
    if (ch>=c_max_channels || !radioChKnown[ch] || !radioCh[ch].has_settings ||
        radioCh[ch].role==meshtastic_Channel_Role_DISABLED) return false;
    if (radioCh[ch].role!=meshtastic_Channel_Role_SECONDARY || radioCh[ch].settings.psk.size) return true;
    // Do not bind an inherited secondary until its primary is known.
    for (unsigned i=0;i<c_max_channels;++i)
        if (radioChKnown[i] && radioCh[i].has_settings && radioCh[i].role==meshtastic_Channel_Role_PRIMARY) return true;
    return false;
}

bool HorizonView::mapTxReady(uint8_t ch) const
{
    return ownNode && ownNode!=UINT32_MAX && radioConnected() && mapChannelReady(ch) &&
           (!gotLoRa || (lora.tx_enabled && lora.region));
}

bool HorizonView::mapCanPublish() const
{
    return HorizonConfig::instance().hasRankPermission(HorizonProfileRuntime::characterPermissionRank(),
                                                        HorizonConfig::kPermPoiEditAny);
}

bool HorizonView::mapPeerCan(uint32_t from, uint8_t permission) const
{
    const auto *d=store.findDossier(from);
    return d && d->hasStableKeys &&
           HorizonConfig::instance().hasRankPermission(HorizonProfileRuntime::permissionRankForKey(d->rankId),permission);
}

bool HorizonView::mapCommitLocal(GmPoi &p, bool own)
{
    const auto &cfg=HorizonConfig::instance();
    const auto ch=cfg.generalCh;
    const auto *old=mapStore.find(p.id);
    const auto scope=mapScope(ch);
    if (old && old->scope && old->scope!=mapScope(old->ch)) return false;
    p.groupOnly=p.shared && !p.dmPeer && p.ch!=ch;
    if (((old && old->isGlobal(ch)) || p.isGlobal(ch)) && !mapChannelReady(ch)) return false;
    if (p.isGlobal(ch)) {
        const auto actor=ownNode ? ownNode : cfg.meshNode;
        if (!actor || actor==UINT32_MAX || mapStore.retired(p.id,ch,scope)) return false;
        if (old && old->sameContent(p)) { p=*old; return true; }
        if (old && old->revision>=UINT32_MAX-1) return false;
        p.revision=old ? old->revision+1 : 1;
        p.editor=actor;
        p.scope=scope;
    } else {
        p.revision=p.editor=p.scope=0;
        if (old && old->isGlobal(ch)) {
            // Moving to a private destination ends the public ID permanently.
            if (!own || !mapAllocId(p.id,sizeof(p.id))) return false;
            return mapStore.retireGlobal(old->id,ch,scope,&p);
        }
    }
    return mapStore.commitPoint(p,own);
}

bool HorizonView::mapRequestRefresh()
{
    const auto now=millis();
    const uint8_t ch=HorizonConfig::instance().generalCh;
    auto &sync=poiRefresh;
    if (!mapTxReady(ch) ||
        HzWallet::queuePressure().defer(now) ||
        (sync.receiving(now,ch) && now-sync.requestMs<GmPoiRefresh::kCooldownMs)) return false;
    char frame[221]="GM:POI:SYNC2:";
    GmPoiSummary(mapStore,ch,mapScope(ch)).encode(frame+strlen(frame));
    if (sendChannelRaw(ch,frame)==HzTxResult::Rejected) return false;
    sync.requested=true;
    sync.requestMs=now;
    sync.requestCh=ch;
    sync.wants.clear();
    return true;
}

bool HorizonView::mapPublishChanges()
{
    const auto now=millis();
    const uint8_t ch=HorizonConfig::instance().generalCh;
    auto &sync=poiRefresh;
    if (!mapTxReady(ch) || !mapCanPublish() || HzWallet::queuePressure().defer(now) ||
        !sync.pending.empty() || (sync.offering && now-sync.offerMs<GmPoiRefresh::kCooldownMs)) return false;
    char frame[221]="GM:POI:PUSH2:";
    GmPoiSummary(mapStore,ch,mapScope(ch)).encode(frame+strlen(frame));
    announceDossier(false);
    if (sendChannelRaw(ch,frame)==HzTxResult::Rejected) return false;
    sync.offering=true;
    sync.offerMs=now;
    sync.responseCh=ch;
    sync.servedMask=0;
    return true;
}

void HorizonView::mapSyncControl(uint32_t from, uint8_t ch, const char *control)
{
    const auto &cfg=HorizonConfig::instance();
    if (!ownNode || ch!=cfg.generalCh || !mapChannelReady(ch) || !radioConnected() || from==UINT32_MAX) return;
    auto &sync=poiRefresh;
    const auto now=millis();
    const uint32_t scope=mapScope(ch);
    if (!strncmp(control,"DEL2:",5)) {
        // An explicit ID is mandatory even if the point is missing locally.
        const char *id=control+5;
        if (!gmPoiIdOk(id) || !gmPoiAuthorNode(id) ||
            (from!=gmPoiAuthorNode(id) && !mapPeerCan(from,HorizonConfig::kPermPoiDeleteAny))) return;
        if (mapStore.retired(id,ch,scope)) {
            // Another authorized responder has covered this exact deletion.
            for (auto it=sync.pending.begin();it!=sync.pending.end();++it)
                if (!it->empty() && (*it)[0]=='!' && !strcmp(it->c_str()+1,id)) {
                    sync.pending.erase(it);
                    break;
                }
            return;
        }
        if (!sync.receiving(now,ch)) return;
        const auto *p=mapStore.find(id);
        if (p && !p->isGlobal(ch)) return;
        const bool changed=p!=nullptr;
        if (!mapStore.retireGlobal(id,ch,scope)) {
            if (ui) ui->toast("Не удалось сохранить точку");
        } else if (changed && ui) ui->mapOnNetUpdate();
        return;
    }
    if (!mapTxReady(ch)) return;
    if (!strncmp(control,"GET2:",5)) {
        uint32_t target=0, mask=0;
        if (strlen(control)!=20 || control[13]!=':' ||
            !HorizonFileParsing::parseUnsigned(control+5,control+13,16,target) ||
            !HorizonFileParsing::parseUnsigned(control+14,control+20,16,mask) || !mask) return;
        if (target==ownNode && sync.offering && sync.responseCh==ch &&
            now-sync.offerMs<GmPoiRefresh::kWindowMs && mapCanPublish()) {
            const uint32_t additional=mask & ~sync.servedMask;
            if (additional) mapQueueRefresh(ch,from,additional,true);
        } else if (sync.receiving(now,ch)) {
            for (auto &want:sync.wants)
                if (want.publisher==target) want.mask &= ~mask;
        }
        return;
    }
    const bool offer=!strncmp(control,"PUSH2:",6);
    if (!offer && strncmp(control,"SYNC2:",6)) return;
    if (offer && !mapPeerCan(from,HorizonConfig::kPermPoiEditAny)) return;
    uint32_t mask=0;
    if (!GmPoiSummary(mapStore,ch,scope).difference(control+6,offer,mask) || !mask) return;
    if (!offer) { mapQueueRefresh(ch,from,mask,false); return; }
    for (auto &want:sync.wants) {
        if (want.publisher!=from) continue;
        want.mask|=mask;
        return;
    }
    if (sync.wants.size()>=4) {
        if (ui) ui->toast("Сверка точек не завершена");
        return;
    }
    sync.requested=true;
    sync.requestMs=now;
    sync.requestCh=ch;
    const auto due=now+1200u+((ownNode*2654435761u)^from)%9000u;
    sync.wants.push_back({from,mask,due,now,0});
}

void HorizonView::mapQueueRefresh(uint8_t ch, uint32_t requester, uint32_t mask, bool publishing)
{
    const auto &cfg=HorizonConfig::instance();
    const auto now=millis();
    auto &sync=poiRefresh;
    const bool merge=!sync.pending.empty() && sync.responseCh==ch;
    if (ch!=cfg.generalCh || !mapTxReady(ch) || (!sync.pending.empty() && !merge)) return;
    // Requests from multiple listeners may differ. Add the missing groups
    // without rewinding a packet already in flight or extending the deadline.
    if (!publishing) {
        if (!merge && (!sync.responded || sync.responseCh!=ch || now-sync.responseMs>=GmPoiRefresh::kCooldownMs))
            sync.answeredMask=0;
        mask &= ~sync.answeredMask;
    }
    if (merge) mask &= ~(sync.answeredMask | (sync.publishing ? sync.servedMask : 0));
    if (!mask) return;
    const auto scope=mapScope(ch);
    const bool editor=mapCanPublish();
    const bool canDelete=cfg.hasRankPermission(HorizonProfileRuntime::characterPermissionRank(),HorizonConfig::kPermPoiDeleteAny);
    bool relay=false;
    // Pop from the back. Append the removals last so a full map can make room.
    auto addPoint=[&](const GmPoi &p,bool mine) {
        if (!p.isGlobal(ch) || !(GmPoiSummary::bucketMask(p.id)&mask) || (p.scope && p.scope!=scope)) return;
        const auto author=gmPoiAuthorNode(p.id);
        if (mine ? author!=ownNode : (!editor || (author==requester && !p.revision && !publishing))) return;
        if (!mine) relay=true;
        if (merge) sync.pending.insert(sync.pending.begin(),p.id);
        else sync.pending.emplace_back(p.id);
    };
    if (editor) for (const auto &p:mapStore.net()) addPoint(p,false);
    for (const auto &p:mapStore.my()) addPoint(p,true);
    for (const auto &d:mapStore.removals()) {
        if (d.ch!=ch || d.scope!=scope || !(mask&GmPoiSummary::bucketMask(d.id,true))) continue;
        if (gmPoiAuthorNode(d.id)!=ownNode) {
            if (!canDelete) continue;
            relay=true;
        }
        auto where=sync.pending.end();
        if (sync.part && where!=sync.pending.begin()) --where;
        sync.pending.insert(where,std::string("!")+d.id);
    }
    if (sync.pending.empty()) return;
    if (publishing) sync.servedMask|=mask;
    else sync.answeredMask|=mask;
    if (merge) {
        sync.publishing |= publishing;
        return;
    }
    if (publishing) sync.answeredMask=0;
    if (relay && !publishing) announceDossier(false);
    sync.publishing=publishing;
    sync.responded=true;
    sync.responseMs=now;
    sync.responseCh=ch;
    sync.nextMs=now+1200+(ownNode%23)*170;
    sync.part=sync.failures=0;
}

void HorizonView::mapRefreshTick(uint32_t nowMs)
{
    auto &sync=poiRefresh;
    const auto &cfg=HorizonConfig::instance();
    if (!mapTxReady(cfg.generalCh)) {
        sync={};
        return;
    }
    for (auto it=sync.wants.begin();it!=sync.wants.end();) {
        if (!it->mask || !sync.receiving(nowMs,cfg.generalCh) || nowMs-it->start>=20000) {
            if (ui && it->mask) ui->toast("Сверка точек не завершена");
            it=sync.wants.erase(it);
            continue;
        }
        if (int32_t(nowMs-it->next)<0) { ++it; continue; }
        if (!mapPeerCan(it->publisher,HorizonConfig::kPermPoiEditAny)) {
            if (ui && it->mask) ui->toast("Сверка точек не завершена");
            it=sync.wants.erase(it);
            continue;
        }
        if (HzWallet::queuePressure().defer(nowMs)) { it->next=nowMs+500; return; }
        char frame[48];
        snprintf(frame,sizeof(frame),"GM:POI:GET2:%08x:%06x",unsigned(it->publisher),unsigned(it->mask));
        const bool rejected=sendChannelRaw(sync.requestCh,frame)==HzTxResult::Rejected;
        if (rejected && ++it->attempts<3) {
            it->next=nowMs+1700;
        } else {
            if (rejected && ui) ui->toast("Сверка точек не завершена");
            sync.wants.erase(it);
        }
        sync.nextMs=nowMs+1700;
        for (auto &want:sync.wants)
            if (int32_t(want.next-sync.nextMs)<0) want.next=sync.nextMs;
        return;
    }
    if (sync.pending.empty() || int32_t(nowMs-sync.nextMs)<0) return;
    sync.nextMs=nowMs+1700;
    if (sync.responseCh!=cfg.generalCh || nowMs-sync.responseMs>=GmPoiRefresh::kWindowMs ||
        (sync.publishing && !mapCanPublish())) {
        sync.pending.clear();
        sync.current={};
        return;
    }
    if (HzWallet::queuePressure().defer(nowMs)) return;
    const auto &id=sync.pending.back();
    bool blocked=false;
    if (id[0]=='!') {
        if (mapStore.retired(id.c_str()+1,sync.responseCh,mapScope(sync.responseCh)) &&
            (gmPoiAuthorNode(id.c_str()+1)==ownNode ||
             cfg.hasRankPermission(HorizonProfileRuntime::characterPermissionRank(),HorizonConfig::kPermPoiDeleteAny))) {
            char frame[52];
            snprintf(frame,sizeof(frame),"GM:POI:DEL2:%s",id.c_str()+1);
            blocked=sendChannelRaw(sync.responseCh,frame)==HzTxResult::Rejected;
        }
    } else {
        const auto *p=mapStore.find(id.c_str());
        if (p && p->isGlobal(sync.responseCh) && (!p->scope || p->scope==mapScope(sync.responseCh)) &&
            (!sync.part || (p->sameContent(sync.current) && p->revision==sync.current.revision && p->editor==sync.current.editor))) {
            if (!sync.part) sync.current=*p;
            blocked=!mapSendPoint(sync.current,UINT32_MAX,&sync.part);
            if (!blocked && sync.part) { sync.failures=0; return; }
        }
    }
    if (blocked && ++sync.failures<3) return;
    if (blocked && ui && sync.publishing) ui->toast("Сверка точек не завершена");
    sync.part=sync.failures=0;
    sync.current={};
    sync.pending.pop_back();
}

bool HorizonView::mapSendPoint(const GmPoi &p, uint32_t to, uint8_t *refreshPart)
{
    if (!radioConnected())
        return false;
    const HorizonConfig &cfg = HorizonConfig::instance();
    const uint8_t ch = p.ch > 7 ? cfg.generalCh : p.ch;
    if (p.groupOnly && to==UINT32_MAX && ch==cfg.generalCh) return false;
    if (refreshPart && (to != 0xFFFFFFFFu || !p.isGlobal(cfg.generalCh))) return false;
    if (gmPoiAuthorNode(p.id) != ownNode && (to != 0xFFFFFFFFu || !p.isGlobal(cfg.generalCh))) return false;
    // Права игровых званий задаются в профиле. Это игровые ограничения интерфейса,
    // не криптографическая аутентификация участника в радиосети.
    if (to == 0xFFFFFFFFu && ch == cfg.generalCh) {
        const GmPoi *existing = mapStore.find(p.id);
        const uint32_t author = gmPoiAuthorNode(p.id);
        const bool editingOwn = existing && existing->shared && author == ownNode;
        if (author != ownNode) {
            if (!existing || !existing->isGlobal(cfg.generalCh)) return false;
            if (!cfg.hasRankPermission(HorizonProfileRuntime::characterPermissionRank(), HorizonConfig::kPermPoiEditAny))
                return false;
        } else if (!editingOwn &&
                   !cfg.hasRankPermission(HorizonProfileRuntime::characterPermissionRank(), HorizonConfig::kPermPoiCreateGlobal)) {
            return false;
        }
    }
    // Защитить формат даже при вызове не из формы или из старого файла.
    auto badField = [](const std::string &s) {
        return s.find_first_of("|\r\n") != std::string::npos || s.find('\0') != std::string::npos;
    };
    if (!gmPoiIdOk(p.id) || p.type >= HZ_POI_COUNT || p.x > 1000 || p.y > 1000 || p.name.empty() ||
        p.sender.empty() || p.name.size() > 128 || p.sender.size() > 96 || p.comment.size() > 768 ||
        gmUtf8Len(p.name.c_str()) > GmMapStore::kMaxNameChars || gmUtf8Len(p.sender.c_str()) > 20 ||
        gmUtf8Len(p.comment.c_str()) > GmMapStore::kMaxCommentChars ||
        badField(p.name) || badField(p.sender) || badField(p.comment))
        return false;
    // Only polygons require POIA. Ordinary POI and POI2 stay byte-compatible.
    const char *prefix = p.area.count ? kAreaPrefix : (p.tab ? kPoi2Prefix : kPoiPrefix);
    char extension[60] = {};
    if (p.area.count) {
        char vertices[52];
        if (!p.area.encode(vertices, sizeof(vertices), p.x, p.y)) return false;
        snprintf(extension, sizeof(extension), "%u|%s|", (unsigned)p.tab, vertices);
    } else if (p.tab)
        snprintf(extension, sizeof(extension), "%u|", (unsigned)p.tab);
    char tag[28]={};
    if (p.revision && to==UINT32_MAX && p.isGlobal(cfg.generalCh)) {
        if (!p.editor || (p.scope && p.scope!=mapScope(ch))) return false;
        // A live edit must name its radio sender. This is a role check only.
        // On refresh, keep the editor ID for deterministic conflict ordering.
        snprintf(tag,sizeof(tag),"%s!%x.%x:",refreshPart ? "~" : "",unsigned(p.revision),unsigned(p.editor));
    } else if (refreshPart) strcpy(tag,"~");
    char head[256];
    int headLen = snprintf(head, sizeof(head), "%s%s%s|1|1|%u|%s|%u|%u|%s|%s", prefix, tag, p.id,
                           p.type, p.name.c_str(), p.x, p.y, p.sender.c_str(), extension);
    if (headLen < 0 || headLen > 216)
        return false;
    size_t chunkMax = (size_t)(220 - headLen);
    if (chunkMax > kPoiChunkMax)
        chunkMax = kPoiChunkMax;
    // Сначала нарезать весь комментарий. Если он не помещается в восемь
    // частей, не слать заведомо усечённую точку.
    const char *cm = p.comment.c_str();
    size_t off[8] = {0};
    uint8_t total = 0;
    size_t pos = 0, len = strlen(cm);
    while (pos < len && total < kPoiTotalMax) {
        size_t l = gmChunkLen(cm + pos, chunkMax);
        if (l == 0)
            return false; // некорректная UTF-8 граница или слишком длинная шапка
        off[total++] = pos;
        pos += l;
    }
    if (total == 0)
        total = 1; // пустой комментарий - одна часть без чанка
    if (pos < len) {
        ILOG_INFO("Horizon: POI '%s' does not fit in %u parts", p.id, (unsigned)kPoiTotalMax);
        return false;
    }
    if (refreshPart && *refreshPart >= total) return false;
    for (uint8_t i = refreshPart ? *refreshPart : 0; i < total; i++) {
        size_t start = off[i];
        size_t end = (i + 1 < total) ? off[i + 1] : pos;
        char chunk[kPoiChunkMax + 1];
        size_t cl = end - start;
        if (cl > kPoiChunkMax)
            cl = kPoiChunkMax;
        memcpy(chunk, cm + start, cl);
        chunk[cl] = '\0';
        char buf[256];
        int written = snprintf(buf, sizeof(buf), "%s%s%s|%u|%u|%u|%s|%u|%u|%s|%s%s", prefix,
                               tag, p.id, total, i + 1,
                               p.type, p.name.c_str(), p.x, p.y, p.sender.c_str(), extension, chunk);
        if (written < 0 || written > 220) return false;
        if (to == 0xFFFFFFFFu) {
            if (sendChannelRaw(ch, buf) == HzTxResult::Rejected)
                return false; // предыдущие части уже могли попасть в очередь
        } else if (!mapSendDmRaw(to, ch, buf))
            return false;
        if (refreshPart) {
            *refreshPart = i + 1 < total ? i + 1 : 0;
            return true;
        }
    }
    ILOG_INFO("Horizon: POI '%s' sent (%u part(s))", p.id, (unsigned)total);
    return true;
}

bool HorizonView::mapSendDelete(const char *id, uint8_t ch)
{
    if (!radioConnected() || !id || !*id)
        return false;
    HorizonConfig &cfg = HorizonConfig::instance();
    const uint8_t sendCh = ch > 7 ? cfg.generalCh : ch;
    if (gmPoiAuthorNode(id) != ownNode &&
        (sendCh != cfg.generalCh ||
         !cfg.hasRankPermission(HorizonProfileRuntime::characterPermissionRank(), HorizonConfig::kPermPoiDeleteAny)))
        return false;
    char buf[64];
    const auto rank = HorizonProfileRuntime::characterPermissionRank();
    const unsigned wireRank = rank < HorizonStrings::kRankCount ? rank : 0;
    snprintf(buf, sizeof(buf), "%s%s|%u|%u", kPoiDelPrefix, id, (unsigned)ownNode, wireRank);
    if (sendChannelRaw(sendCh, buf) == HzTxResult::Rejected)
        return false;
    ILOG_INFO("Horizon: POID '%s' sent", id);
    return true;
}

bool HorizonView::mapSendPointDm(const GmPoi &p, uint32_t peer)
{
    if (!peer || peer == 0xFFFFFFFFu)
        return false;
    GmPoi out = p;
    out.ch = nodeChannel(peer); // как у чата с узлом; оригинал не изменяем
    if (!mapSendPoint(out, peer))
        return false;
    // Текстовая ссылка идёт после частей: она переживает перезагрузку как
    // обычное сообщение и видна обоим участникам диалога в истории.
    char link[160];
    snprintf(link, sizeof(link), "%s%s|%s", kGmPoiLinkPrefix, p.id, p.name.c_str());
    sendDirectMessage(peer, link);
    return true;
}

bool HorizonView::mapSendDmRaw(uint32_t peer, uint8_t ch, const char *text)
{
    if (!text || !*text || !radioConnected())
        return false;
    std::string s = text;
    truncate230(s);
    uint32_t reqId = requests.addRequest(peer, ResponseHandler::TextMessageRequest, nullptr, nullptr);
    HzTxResult result = radioTx->sendDirectText(peer, {ch, nodeHopLimit(peer), getActTime(), reqId}, s.c_str());
    if (result == HzTxResult::Rejected) {
        requests.removeRequest(reqId);
        return false;
    }
    // ACK от пира сам снимет заявку (handleTextDelivery терпит чужие reqId).
    return true; // Unknown в текущем Meshtastic сохраняет прежнее поведение
}

bool HorizonView::mapSendDeleteDm(const char *id, uint32_t peer)
{
    if (!radioConnected() || !id || !*id || !peer || peer == 0xFFFFFFFFu)
        return false;
    if (gmPoiAuthorNode(id) != ownNode)
        return false;
    char buf[64];
    const auto rank = HorizonProfileRuntime::characterPermissionRank();
    const unsigned wireRank = rank < HorizonStrings::kRankCount ? rank : 0;
    snprintf(buf, sizeof(buf), "%s%s|%u|%u", kPoiDelPrefix, id, (unsigned)ownNode, wireRank);
    return mapSendDmRaw(peer, nodeChannel(peer), buf);
}

bool HorizonView::mapDeletePoint(const char *id)
{
    if (!id || !*id)
        return false;
    const GmPoi *p = mapStore.find(id);
    if (!p)
        return false;
    // Запечённые канала не имеют (0xFF) - удаление в общий.
    uint8_t ch = p->ch > 7 ? HorizonConfig::instance().generalCh : p->ch;
    bool shared = p->shared;
    bool imported = p->sourceId[0] != '\0';
    uint32_t peer = p->dmPeer;
    if (shared && !imported && gmPoiAuthorNode(id) != ownNode &&
        (ch != HorizonConfig::instance().generalCh ||
         !HorizonConfig::instance().hasRankPermission(
             HorizonProfileRuntime::characterPermissionRank(), HorizonConfig::kPermPoiDeleteAny))) {
        if (ui)
            ui->toast("Недостаточно прав для удаления общей точки");
        return false;
    }
    char savedId[28];
    strcpy(savedId,p->id);
    id=savedId;
    const bool movedGroup=p->groupOnly && ch==HorizonConfig::instance().generalCh;
    if (p->isGlobal(HorizonConfig::instance().generalCh)) {
        if (!mapChannelReady(ch)) {
            if (ui) ui->toast("Общий канал недоступен");
            return false;
        }
        if (!mapStore.retireGlobal(id,ch,mapScope(ch))) {
            if (ui) ui->toast("Не удалось сохранить точку");
            return false;
        }
    } else if (!mapStore.removeEverywhere(id)) return false;
    // Личная копия чужой точки живёт только у меня: в эфир про её удаление
    // сообщать некому и незачем.
    if (imported || !shared || movedGroup)
        return true;
    if (peer)
        mapSendDeleteDm(id, peer); // best-effort: офлайн - только локально
    else
        mapSendDelete(id, ch); // best-effort: офлайн - только локально
    return true;
}

void HorizonView::handlePoiBeacon(uint32_t from, uint32_t to, uint8_t ch, const char *msg, bool canNotify)
{
    if (from == 0 || from == UINT32_MAX || from == ownNode || !msg ||
        (to != 0xFFFFFFFFu && (!ownNode || to != ownNode)))
        return;
    if (ch > 7) return;
    if (!strcmp(msg, "GM:POI:SYNC1")) {
        if (canNotify && to == 0xFFFFFFFFu) mapQueueRefresh(ch, from);
        return;
    }
    if (!strncmp(msg,kPoiPrefix,kPoiPrefixLen) && msg[kPoiPrefixLen]>='A' && msg[kPoiPrefixLen]<='Z') {
        if (canNotify && to==UINT32_MAX) mapSyncControl(from,ch,msg+kPoiPrefixLen);
        return;
    }
    const bool v2 = !strncmp(msg, kPoi2Prefix, kPoi2PrefixLen);
    const bool polygon = !strncmp(msg, kAreaPrefix, kAreaPrefixLen);
    if (!polygon && !v2 && strncmp(msg, kPoiPrefix, kPoiPrefixLen))
        return;
    const char *p = msg + (polygon ? kAreaPrefixLen : (v2 ? kPoi2PrefixLen : kPoiPrefixLen));
    const bool refresh = *p == '~';
    if (refresh) ++p;
    uint32_t revision=0, editor=0;
    if (*p=='!') {
        const char *dot=strchr(++p,'.');
        const char *end=dot ? strchr(dot+1,':') : nullptr;
        if (!canNotify || to!=UINT32_MAX || ch!=HorizonConfig::instance().generalCh || !end ||
            !HorizonFileParsing::parseUnsigned(p,dot,16,revision) || !revision || revision==UINT32_MAX ||
            !HorizonFileParsing::parseUnsigned(dot+1,end,16,editor) || !editor || editor==UINT32_MAX ||
            (!refresh && editor!=from)) return;
        p=end+1;
    }
    const char *sep = strchr(p, '|');
    if (!sep || sep == p || (size_t)(sep - p) > 27)
        return;
    char id[28];
    memcpy(id, p, (size_t)(sep - p));
    id[sep - p] = '\0';
    if (!gmPoiIdOk(id))
        return;
    const uint32_t author = gmPoiAuthorNode(id);
    const auto &cfg = HorizonConfig::instance();
    const GmPoi *known = mapStore.find(id);
    if (!author || (refresh && (!canNotify || to != 0xFFFFFFFFu || ch != cfg.generalCh))) return;
    const bool global=to==UINT32_MAX && ch==cfg.generalCh;
    const auto scope=global ? mapScope(ch) : 0;
    if (global && (!mapChannelReady(ch) || mapStore.retired(id,ch,scope) ||
                   (known && (known->groupOnly || (known->scope && known->scope!=scope))))) return;
    if (global && known && (known->revision>revision ||
        (revision && known->revision==revision && known->editor>editor))) return;
    if (from != author) {
        // A third party must have a known role in this profile. Never trust
        // a rank, sender label, or permission supplied by a point packet.
        if (!canNotify || to != 0xFFFFFFFFu || ch != cfg.generalCh ||
            (known ? !known->isGlobal(ch) : (!refresh || author == ownNode))) return;
        const auto *dossier = store.findDossier(from);
        if (!dossier || !dossier->hasStableKeys ||
            !cfg.hasRankPermission(HorizonProfileRuntime::permissionRankForKey(dossier->rankId),
                                   HorizonConfig::kPermPoiEditAny)) return;
    }
    if (known && to == 0xFFFFFFFFu && (!canNotify || known->ch != ch || known->dmPeer || !known->shared))
        return;
    // Только десятичные цифры и uint32 без переполнения на ESP и на хосте.
    auto number = [](const char *&cursor, uint32_t &value) {
        const char *end = strchr(cursor, '|');
        if (!end || !HorizonFileParsing::parseUnsigned(cursor, end, 10, value))
            return false;
        cursor = end + 1;
        return true;
    };
    const char *cursor = sep + 1;
    uint32_t total = 0, idx = 0, type = 0, x = 0, y = 0, tab = 0;
    if (!number(cursor, total) || !number(cursor, idx) || !number(cursor, type))
        return;
    const char *name = cursor;
    const char *s4 = strchr(name, '|');
    if (!s4 || s4 == name || (size_t)(s4 - name) > 128)
        return;
    cursor = s4 + 1;
    if (!number(cursor, x) || !number(cursor, y))
        return;
    const char *sender = cursor;
    const char *s6 = strchr(sender, '|');
    if (!s6 || s6 == sender || (size_t)(s6 - sender) > 96)
        return;
    cursor = s6 + 1;
    if ((v2 || polygon) && (!number(cursor, tab) || (v2 && tab == 0) || tab > 255))
        return;
    GmArea area;
    if (polygon) {
        const char *end = strchr(cursor, '|');
        if (!end || x > 1000 || y > 1000 || !area.parse(cursor, end, x, y)) return;
        cursor = end + 1;
    }
    const char *chunk = cursor;
    if (total < 1 || total > kPoiTotalMax || idx < 1 || idx > total || type >= HZ_POI_COUNT ||
        x > 1000 || y > 1000 || strlen(chunk) > kPoiChunkMax ||
        strchr(name, '\n') || strchr(name, '\r'))
        return;
    if (refresh) {
        if (!known && mapStore.sharedCount() >= GmMapStore::kMaxShared) {
            if (idx==1 && ui && poiRefresh.receiving(millis(),ch)) ui->toast("Нет места для точек");
            return;
        }
        // Only a valid first fragment may suppress an unsent copy. If two
        // senders started simultaneously neither may abandon a partial point.
        if (known && idx == 1 && revision==known->revision && editor==known->editor) {
            auto &queue = poiRefresh.pending;
            for (auto it = queue.begin(); it != queue.end(); ++it) {
                if (*it != id) continue;
                const bool current = it + 1 == queue.end();
                if (current && poiRefresh.part) break;
                if (current) {
                    poiRefresh.failures = 0;
                    poiRefresh.current = {};
                }
                queue.erase(it);
                break;
            }
        }
        if (!poiRefresh.receiving(millis(),ch)) return;
        if (known && (!revision || (revision==known->revision && editor==known->editor))) return;
    }
    if (known && revision && known->revision==revision && known->editor==editor) return;
    // Точку неизвестного этажа сохраняем с её ID, но не показываем на
    // другой карте: она станет доступна, если позднее установить этот этаж.
    // Личная доставка = пакет адресован лично мне. У личной копии свой ID,
    // поэтому сборщики для эфира и для лички не должны схлопываться.
    const bool direct = ownNode != 0 && to == ownNode;
    purgePoiRx(millis());
    GmPoiRx *rx = nullptr;
    for (GmPoiRx &r : poiRx_) {
        if (r.from == from && r.refresh == refresh && r.ch == ch && r.head.revision==revision && r.head.editor==editor && !strcmp(r.id, id) && r.direct == direct) {
            rx = &r;
            break;
        }
    }
    if (!rx) {
        // Сборки лежат по порядку добавления - первая самая старая.
        if (poiRx_.size() >= kPoiRxMax)
            poiRx_.erase(poiRx_.begin());
        GmPoiRx nr;
        nr.from = from;
        nr.refresh = refresh;
        strcpy(nr.id, id);
        strcpy(nr.head.id, id);
        nr.total = (uint8_t)total;
        nr.t0 = millis();
        nr.ch = ch > 7 ? 0 : ch;
        nr.direct = direct;
        nr.head.revision=revision;
        nr.head.editor=editor;
        nr.head.scope=scope;
        nr.head.type = (uint8_t)type;
        nr.head.tab = (uint8_t)tab;
        nr.head.area = area;
        nr.head.name.assign(name, (size_t)(s4 - name));
        nr.head.x = (uint16_t)x;
        nr.head.y = (uint16_t)y;
        nr.head.sender.assign(sender, (size_t)(s6 - sender));
        nr.head.shared = true;
        nr.head.groupOnly = !global && !direct;
        nr.head.ch = nr.ch;
        poiRx_.push_back(nr);
        rx = &poiRx_.back();
    } else if (rx->total != total || rx->ch != (ch > 7 ? 0 : ch) || rx->head.tab != tab ||
               !(rx->head.area == area) ||
               rx->head.type != type || rx->head.x != x || rx->head.y != y ||
               rx->head.name.size() != (size_t)(s4 - name) || memcmp(rx->head.name.data(), name, s4 - name) ||
               rx->head.sender.size() != (size_t)(s6 - sender) || memcmp(rx->head.sender.data(), sender, s6 - sender)) {
        return; // части разных этажей/версий/каналов нельзя смешивать
    }
    size_t ci = (size_t)(idx - 1);
    if (rx->have[ci]) {
        if (rx->chunks[ci] != chunk)
            return; // конфликтующий повтор той же части
    } else {
        rx->have[ci] = true;
        rx->got++;
        rx->chunks[ci] = chunk;
    }
    if (rx->got < rx->total)
        return; // ждём остальные части
    // Собралось: склеить, проверить длины в символах, положить.
    GmPoi poi = rx->head;
    for (uint8_t i = 0; i < rx->total; i++)
        poi.comment += rx->chunks[i];
    gmSanitizeField(poi.name.data());
    gmSanitizeField(poi.sender.data());
    gmSanitizeField(poi.comment.data());
    bool ok = !poi.name.empty() && gmUtf8Len(poi.name.c_str()) <= GmMapStore::kMaxNameChars &&
              gmUtf8Len(poi.sender.c_str()) <= 20 &&
              gmUtf8Len(poi.comment.c_str()) <= GmMapStore::kMaxCommentChars &&
              poi.comment.size() <= 768;
    // Сборщик - долой что на успехе, что на провале (битую версию не копим).
    for (auto it = poiRx_.begin(); it != poiRx_.end(); ++it) {
        if (&*it == rx) {
            poiRx_.erase(it);
            break;
        }
    }
    if (!ok) {
        ILOG_INFO("Horizon: POI '%s' dropped (bad lengths)", id);
        return;
    }
    if (direct) {
        // Личная точка - МОЯ независимая копия с новым ID. Исходный ID
        // хранится в sourceId: правка и удаление автором эту копию не
        // затрагивают, а ссылка из чата находит её именно по sourceId.
        if (mapStore.findBySource(id) || mapStore.directDismissed(id))
            return; // повтор доставки или копию уже удалили у себя
        if (mapStore.privCount() >= GmMapStore::kMaxPriv || !mapAllocId(poi.id, sizeof(poi.id))) {
            if (canNotify && ui)
                ui->toast("Нет места для личной точки");
            return;
        }
        strncpy(poi.sourceId, id, sizeof(poi.sourceId) - 1);
        poi.shared = false;
        poi.dmPeer = 0;
        if (!mapStore.commitPoint(poi, true)) return;
    } else {
        if (!mapStore.find(id) && mapStore.sharedCount() >= GmMapStore::kMaxShared) {
            ILOG_INFO("Horizon: POI '%s' dropped (pool full)", id);
            return; // молча: тост на каждый чужой маяк - спам
        }
        if (known && known->sameContent(poi) && known->revision==revision && known->editor==editor) return;
        if (known && from != author) poi.sender = known->sender;
        if (!mapStore.commitPoint(poi, mapStore.isMine(id))) {
            if (canNotify && ui) ui->toast("Не удалось сохранить точку");
            return;
        }
    }
    ILOG_INFO("Horizon: POI '%s' stored (%u part(s), direct=%d)", id, (unsigned)total, direct ? 1 : 0);
    if (canNotify && ui) {
        ui->mapOnNetUpdate();
        if (!refresh) ui->onMapPoint(poi.id, poi.name.c_str());
    }
}

void HorizonView::handlePoiDelete(uint32_t from, uint32_t to, uint8_t ch, const char *msg, bool canNotify)
{
    // Удаление общей точки рассылается только в общий канал. DM-сообщение
    // не должно удалять общую точку или личные копии на других устройствах.
    if (from == 0 || from == ownNode || !msg || to != 0xFFFFFFFFu ||
        strncmp(msg, kPoiDelPrefix, kPoiDelPrefixLen))
        return;

    const char *idBegin = msg + kPoiDelPrefixLen;
    const char *firstSep = strchr(idBegin, '|');
    if (!firstSep || firstSep == idBegin || (size_t)(firstSep - idBegin) > 27)
        return;
    const char *secondSep = strchr(firstSep + 1, '|');
    if (!secondSep || !secondSep[1] || strchr(secondSep + 1, '|'))
        return;

    char id[28];
    const size_t idLength = (size_t)(firstSep - idBegin);
    memcpy(id, idBegin, idLength);
    id[idLength] = '\0';
    if (!gmPoiIdOk(id))
        return;

    auto parseDecimal = [](const char *begin, const char *end, uint32_t &out) {
        if (!begin || begin == end)
            return false;
        uint32_t value = 0;
        for (const char *p = begin; p < end; ++p) {
            if (*p < '0' || *p > '9')
                return false;
            const uint32_t digit = (uint32_t)(*p - '0');
            if (value > (0xFFFFFFFFu - digit) / 10u)
                return false;
            value = value * 10u + digit;
        }
        out = value;
        return true;
    };

    uint32_t claimedNode = 0, claimedRank = 0;
    if (!parseDecimal(firstSep + 1, secondSep, claimedNode) ||
        !parseDecimal(secondSep + 1, secondSep + 1 + strlen(secondSep + 1), claimedRank) ||
        claimedNode != from || claimedRank >= HorizonStrings::kRankCount)
        return;

    const GmPoi *existing = mapStore.find(id);
    if (!canNotify || from==UINT32_MAX || (existing && (!existing->shared || existing->dmPeer || existing->sourceId[0]))) return;
    const auto &cfg = HorizonConfig::instance();
    // The delete can overtake a multi-part creation. Preserve a valid
    // deletion even when the receiving panel has no complete record yet.
    if (!existing && (!gmPoiAuthorNode(id) || ch!=cfg.generalCh)) return;
    if (ch==cfg.generalCh && (!mapChannelReady(ch) || (existing && existing->groupOnly))) return;
    const uint8_t target = !existing || existing->ch == 0xFF ? cfg.generalCh : existing->ch;
    if (ch != target || ch > 7) return;
    bool authorized = gmPoiAuthorNode(id) == from;
    if (!authorized && ch == cfg.generalCh) {
        const auto *dossier = store.findDossier(from);
        if (dossier && dossier->hasStableKeys) {
            const uint8_t rank = HorizonProfileRuntime::permissionRankForKey(dossier->rankId);
            authorized = rank == claimedRank && cfg.hasRankPermission(rank, HorizonConfig::kPermPoiDeleteAny);
        }
    }
    if (!authorized) {
        ILOG_INFO("Horizon: rank %u cannot delete shared POI '%s' from %08x",
                  (unsigned)claimedRank, id, (unsigned)from);
        return;
    }

    if (!existing || existing->isGlobal(cfg.generalCh)) {
        if (mapStore.retired(id,ch,mapScope(ch))) return;
        if (!mapStore.retireGlobal(id,ch,mapScope(ch))) {
            if (ui) ui->toast("Не удалось сохранить точку");
            return;
        }
    } else if (!mapStore.removeEverywhere(id)) return;
    ILOG_INFO("Horizon: POI '%s' deleted by %08x (rank %u)",
              id, (unsigned)from, (unsigned)claimedRank);
    if (canNotify && ui)
        ui->mapOnNetUpdate();
}

void HorizonView::purgePoiRx(uint32_t now)
{
    for (auto it = poiRx_.begin(); it != poiRx_.end();) {
        if (now - it->t0 > kPoiRxTimeoutMs) {
            if (it->refresh && ui && !mapStore.reserved(it->id)) ui->toast("Сверка точек не завершена");
            it = poiRx_.erase(it);
        } else
            ++it;
    }
}

void HorizonView::sendDirectMessage(uint32_t peer, const char *text)
{
    if (!text || !*text || peer == 0 || peer == 0xFFFFFFFFu)
        return;
    if (!radioConnected() && ui)
        ui->toast(HZ_NO_LINK);
    std::string s = text;
    if (s.size() > 230) {
        size_t n = 230;
        while (n > 0 && (s[n] & 0xC0) == 0x80)
            n--;
        s.resize(n);
    }
    uint8_t ch = nodeChannel(peer);
    uint32_t reqId = requests.addRequest(peer, ResponseHandler::TextMessageRequest, nullptr, nullptr);
    HzTxResult result = radioTx->sendDirectText(peer, {ch, nodeHopLimit(peer), getActTime(), reqId}, s.c_str());
    if (result == HzTxResult::Rejected && radioConnected() && ui)
        ui->toast("Личное сообщение не отправлено");
    uint8_t st;
    uint32_t track = 0;
    // After boot, the online list can be empty even when the radio has
    // accepted a unicast. Only an explicit rejection terminates it here.
    if (result == HzTxResult::Rejected) {
        st = kHzSendFailed;
        requests.removeRequest(reqId);
    } else {
        st = kHzSendPending; // ждём ACK (резолв в handleResponse/pollTools)
        track = reqId;
        pendingTexts.push_back({reqId, millis(), peer});
        while (pendingTexts.size() > 16) {
            store.expireText(pendingTexts.front().reqId);
            requests.removeRequest(pendingTexts.front().reqId);
            pendingTexts.erase(pendingTexts.begin());
        }
    }
    store.addMessage(ownNode, peer, ch, getActTime(), s.c_str(), false, st, track);
    msgsDirty = true;
}

void HorizonView::cancelDossierOwner(void)
{
    contactDiscovery = {}; // local reset also invalidates requests using the old identity
    ownerSyncGate = {};
    ownerSyncAttempts = 0;
    // Do not repopulate the radio with defaults if its factory snapshot
    // arrives after a local reset. Explicit provisioning still works.
    ownerPushed = true;
}

void HorizonView::syncDossierOwner(void)
{
    ownerSyncAttempts = 0;
    ownerSyncGate.request();
    flushDossierOwner(millis());
}

void HorizonView::flushDossierOwner(uint32_t nowMs)
{
    constexpr uint32_t retryMs = 5000;
    const auto &cfg = HorizonConfig::instance();
    if (!cfg.meshOwnerManaged) {
        // Settings may have been reset while awaiting the local snapshot.
        ownerSyncGate = {};
        ownerSyncAttempts = 0;
        return;
    }
    if (!ownerSyncGate.due(nowMs, retryMs) || !ownNode || !radioConnected() || !radioTx)
        return;
    HzNodeInfo local;
    if (!findNode(ownNode, local) || !local.hasContactName) {
        // Await the local snapshot without polling the node store at TFT
        // cadence. No command was sent, so retain all four write attempts.
        ownerSyncGate.noteAttempt(nowMs, false);
        return;
    }
    const auto longName = cfg.meshLongName(HorizonProfileRuntime::characterGroupTag());
    const auto shortName = cfg.meshShortName();
    const bool alreadyCurrent = longName == local.longName && shortName == local.shortName;
    if (alreadyCurrent) {
        ownerSyncGate.noteAttempt(nowMs, true);
        return;
    }
    const bool queued = radioTx->configureOwnerNames(ownNode, longName.c_str(), shortName.c_str());
    (void)queued; // Logging may be compiled out.
    // Bound attempts even if a backend never refreshes its local snapshot.
    if (++ownerSyncAttempts >= 4)
        ILOG_WARN("Horizon: mesh owner update not confirmed (last queued=%u)", unsigned(queued));
    ownerSyncGate.noteAttempt(nowMs, ownerSyncAttempts >= 4);
}

bool HorizonView::applyChannelSettings(uint8_t idx, const char *name, uint8_t simpleKey)
{
    if (idx >= c_max_channels)
        return false;
    if (!radioConnected()) {
        if (ui)
            ui->toast(HZ_NO_LINK);
        return false;
    }
    meshtastic_Channel ch{};
    if (radioChKnown[idx])
        ch = radioCh[idx];
    ch.index = (int8_t)idx;
    if (idx == 0)
        ch.role = meshtastic_Channel_Role_PRIMARY;
    else if (ch.role == meshtastic_Channel_Role_DISABLED)
        ch.role = meshtastic_Channel_Role_SECONDARY;
    ch.has_settings = true;
    if (name) HorizonStrings::copyUtf8(ch.settings.name, sizeof(ch.settings.name), name);
    if (simpleKey != 0xFF) {
        if (simpleKey == 0) {
            ch.settings.psk.size = 0;
        } else {
            ch.settings.psk.size = 1;
            ch.settings.psk.bytes[0] = simpleKey; // 1=default, 2..11=simple1..10
        }
    }
    // Игровые чаты не должны утекать в публичный интернет через MQTT-шлюзы.
    ch.settings.uplink_enabled = false;
    ch.settings.downlink_enabled = false;
    if (ch.settings.id == 0 && ch.settings.name[0]) {
        // Детерминированный id по имени, чтобы все приборы игры сошлись на одном.
        uint32_t h = 5381;
        for (const char *s = ch.settings.name; *s; s++)
            h = ((h << 5) + h) ^ (uint8_t)*s;
        ch.settings.id = h ? h : 1;
    }
    return controller->sendConfig(ch, ownNode);
}

void HorizonView::applyLoRaConfig(int region, int preset, uint32_t hopLimit, bool txEnabled)
{
    if (!radioConnected()) {
        if (ui)
            ui->toast(HZ_NO_LINK);
        return;
    }
    meshtastic_Config_LoRaConfig l = gotLoRa ? lora : meshtastic_Config_LoRaConfig{};
    l.use_preset = true;
    if (region >= 0)
        l.region = (meshtastic_Config_LoRaConfig_RegionCode)region;
    if (preset >= 0)
        l.modem_preset = (meshtastic_Config_LoRaConfig_ModemPreset)preset;
    l.hop_limit = hopLimit;
    l.tx_enabled = txEnabled;
    ILOG_INFO("Horizon: set lora region=%d preset=%d hops=%u tx=%d", region, preset, (unsigned)hopLimit, txEnabled);
    controller->sendConfig(std::move(l), ownNode);
}

void HorizonView::applyDeviceRole(int role)
{
    if (!radioConnected()) {
        if (ui)
            ui->toast(HZ_NO_LINK);
        return;
    }
    meshtastic_Config_DeviceConfig d = gotDevice ? device : meshtastic_Config_DeviceConfig{};
    if (role >= 0)
        d.role = (meshtastic_Config_DeviceConfig_Role)role;
    ILOG_INFO("Horizon: set device role=%d", role);
    controller->sendConfig(std::move(d), ownNode);
}

void HorizonView::silenceFirmwareBuzzer(void)
{
#ifdef HORIZON_PACKET_LINK
    // Зуммер GPIO8 принадлежит панели: прошивочный ExternalNotificationModule
    // иначе пищит RTTTL поверх наших мелодий и в обход бесшумного режима.
    // canBuzz() в прошивке смотрит только на buzzer_mode - его и гасим.
    if (buzzerSilenced || !radioConnected() || !gotDevice)
        return;
    if (device.buzzer_mode == meshtastic_Config_DeviceConfig_BuzzerMode_DISABLED) {
        buzzerSilenced = true;
        return; // уже тихо
    }
    meshtastic_Config_DeviceConfig d = device;
    d.buzzer_mode = meshtastic_Config_DeviceConfig_BuzzerMode_DISABLED;
    ILOG_INFO("Horizon: firmware buzzer off (panel owns GPIO8)");
    controller->sendConfig(std::move(d), ownNode);
    buzzerSilenced = true; // одна попытка за загрузку
#else
    (void)0;
#endif
}

void HorizonView::pushOwnerFromDossier(void)
{
    // set_owner может запланировать перезагрузку. Критерий имени для UI не
    // даёт права посылать конфигурацию: её проверяет сам текущий транспорт
    // по своей записи владельца. Это не аутентификация и не защита от гонок.
    if (ownerPushed || ownNode == 0 || !radioTx)
        return;
    HorizonConfig &cfg = HorizonConfig::instance();
    if (cfg.meshOwnerManaged || !cfg.callsign[0])
        return; // досье не заполнено - радио не трогаем
    const HzAutoOwnerState state = radioTx->autoOwnerState(ownNode);
    if (state == HzAutoOwnerState::AlreadyNamed) {
        ownerPushed = true;
        return; // имя уже осмысленное - не дёргать радио
    }
    if (state != HzAutoOwnerState::FactoryDefault)
        return; // нет нужных сведений или бэкенд не поддерживает автоматику
    if (!radioConnected()) {
        // Сохранить прежнее поведение для отключённого радио: уведомление и
        // единственная попытка за загрузку, без запроса set_owner.
        if (ui)
            ui->toast(HZ_NO_LINK);
        ownerPushed = true;
        return;
    }
    std::string ln = cfg.meshLongName(HorizonProfileRuntime::characterGroupTag());
    std::string sn = cfg.meshShortName();
    ILOG_INFO("Horizon: set owner '%.39s' / '%.4s'", ln.c_str(), sn.c_str());
    // Повторная проверка в транспорте до отправки; её результат не ACK.
    const HzAutoOwnerState result = radioTx->tryAutoOwnerNames(ownNode, ln.c_str(), sn.c_str());
    if (result == HzAutoOwnerState::FactoryDefault || result == HzAutoOwnerState::AlreadyNamed)
        ownerPushed = true; // как прежде, даже если нижний API отказал
}

void HorizonView::rebootNode(void)
{
    cancelRadioTools();
#ifdef HORIZON_PACKET_LINK
    uptime.save(millis());
    // Радио и экран на одном ESP32. Команда reboot идёт в ТУ ЖЕ очередь,
    // что и sendConfig: сначала ядро применит и сохранит настройки (saveChanges),
    // затем запланирует перезапуск с нулевой задержкой. Прямой ESP.restart()
    // здесь терял бы ещё не обработанные правки LoRa/каналов.
    controller->requestReboot(0, ownNode);
#else
    if (!radioConnected()) {
        if (ui)
            ui->toast(HZ_NO_LINK);
        return;
    }
    controller->requestReboot(3, ownNode); // отдельный радиомодуль (UART)
#endif
}

void HorizonView::resetNodeDb(void)
{
    cancelRadioTools();
    if (!radioConnected()) {
        if (ui)
            ui->toast(HZ_NO_LINK);
        return;
    }
    if (!controller || !nodeSource || !nodeWriter) {
        if (ui) ui->toast("Сброс не начат. База узлов недоступна");
        return;
    }
    // Clear even favorites whose nodes have already fallen out of the cache.
    // On a failed write leave both lists intact, before sending the reset.
    auto &cfg = HorizonConfig::instance();
    if (!cfg.favorites.empty()) {
        auto previous = std::move(cfg.favorites);
        cfg.favorites.clear();
        if (!cfg.save()) {
            cfg.favorites.swap(previous);
            if (ui) ui->toast("Не удалось очистить избранное");
            return;
        }
    }
    // Панель тоже забывает чужие узлы, сохраняя свою запись как есть.
    // Сначала собираем ID: изменять базу во время обхода нельзя.
    std::vector<uint32_t> drop;
    forEachNode([&](const HzNodeInfo &node) {
        if (node.id != ownNode)
            drop.push_back(node.id);
    });
    bool removedAll = true;
    for (uint32_t n : drop)
        if (!nodeWriter->removeNode(n)) removedAll = false;
    groupContacts.clear();
    discardRadioCaches(false);
    nodesDirty = true;
    if (!removedAll) {
        if (ui) ui->toast("Не все узлы удалены. Повторите сброс");
        return;
    }
    // Локальный кэш уже очищен. Результат клиента не является ACK от радио;
    // при отказе нельзя говорить, что запрос отправлен или что кэш сохранён.
    const bool requested = controller->requestReset(false, ownNode);
    if (ui)
        ui->toast(requested ? "Сброс запрошен. Выполнение не подтверждено."
                            : "Узлы с экрана удалены. Запрос сброса не подтверждён.");
}

bool HorizonView::factoryResetNode(void)
{
    cancelRadioTools();
    // Controller admission only. A successful request is not a device ACK.
    return radioConnected() && controller && controller->requestReset(true, ownNode);
}

// ---------------- инструменты Mesh ----------------

namespace {
constexpr uint32_t kScanIntervalMs = 2500; // темп замеров сканера
constexpr uint32_t kTraceTimeoutMs = 20000; // ожидание ответа маршрута
constexpr uint8_t kScanCount = 8;           // замеров за один проход
constexpr size_t kStatsMaxNodes = 40;       // лимит таблицы статистики
} // namespace

void HorizonView::notePacketTools(const meshtastic_MeshPacket &p)
{
    if (p.from == 0)
        return;
    // payload_variant — union: зашифрованные пакеты тоже могут попасть
    // в лог, но их содержимое нельзя читать как декодированный Data.
    const bool decoded = p.which_payload_variant == meshtastic_MeshPacket_decoded_tag;
    const meshtastic_PortNum port = decoded ? p.decoded.portnum : meshtastic_PortNum_UNKNOWN_APP;
    // Лог: свои админские пакеты не пишем (как в штатном виде).
    if (!(p.from == ownNode && port == meshtastic_PortNum_ADMIN_APP)) {
        GmPacketEntry e;
        e.time = getActTime();
        e.from = p.from;
        e.to = p.to;
        e.ch = (uint8_t)p.channel;
        e.port = (uint16_t)port;
        e.size = decoded ? (uint16_t)p.decoded.payload.size :
                 p.which_payload_variant == meshtastic_MeshPacket_encrypted_tag ? (uint16_t)p.encrypted.size : 0;
        e.rssi = (int16_t)p.rx_rssi;
        e.snr = p.rx_snr;
        pktLog.push_back(e);
        while (pktLog.size() > kPacketLogMax)
            pktLog.erase(pktLog.begin());
    }
    // Статистика по узлу-отправителю.
    GmNodeStats *st = nullptr;
    for (auto &s : nodeStats_) {
        if (s.node == p.from) {
            st = &s;
            break;
        }
    }
    if (!st) {
        if (nodeStats_.size() >= kStatsMaxNodes)
            return;
        GmNodeStats ns;
        ns.node = p.from;
        nodeStats_.push_back(ns);
        st = &nodeStats_.back();
    }
    switch (port) {
    case meshtastic_PortNum_TEXT_MESSAGE_APP:
    case meshtastic_PortNum_RANGE_TEST_APP:
        st->txt++;
        break;
    case meshtastic_PortNum_POSITION_APP:
        st->pos++;
        break;
    case meshtastic_PortNum_NODEINFO_APP:
        st->inf++;
        break;
    case meshtastic_PortNum_ROUTING_APP:
    case meshtastic_PortNum_TRACEROUTE_APP:
        st->trc++;
        break;
    case meshtastic_PortNum_TELEMETRY_APP:
        if (p.from == ownNode)
            return; // свои батарейные пакеты не считаем (как в штатном виде)
        st->tel++;
        break;
    case meshtastic_PortNum_NEIGHBORINFO_APP:
        st->nbr++;
        break;
    default:
        break;
    }
    st->sum++;
    statsTotal_++;
    toolsDirty = true;
}

std::vector<HorizonView::GmNodeStats> HorizonView::nodeStatsSorted(void) const
{
    std::vector<GmNodeStats> v = nodeStats_;
    // Пузырьком: узлов мало, зато без <algorithm>.
    for (size_t i = 0; i < v.size(); i++) {
        for (size_t j = i + 1; j < v.size(); j++) {
            if (v[j].sum > v[i].sum) {
                GmNodeStats t = v[i];
                v[i] = v[j];
                v[j] = t;
            }
        }
    }
    return v;
}

void HorizonView::clearNodeStats(void)
{
    nodeStats_.clear();
    statsTotal_ = 0;
    toolsDirty = true;
}

bool HorizonView::takeToolsDirty(void)
{
    bool d = toolsDirty;
    toolsDirty = false;
    return d;
}

void HorizonView::cancelRadioTools()
{
    if (scanRunning || scanReq) stopScan();
    if (traceRunning || traceReq) {
        traceFail = true;
        stopTrace();
    }
}

void HorizonView::startScan(uint32_t node)
{
    cancelRadioTools();
    scanNode = node;
    scanCount = 0;
    scanWant = kScanCount;
    scanGot = false;
    scanRssi = 0;
    scanSnr = 0;
    scanDirect = false;
    // Zero is not an immediate deadline in the upper half of millis().
    scanNextMs = millis();
    scanRunning = controller && radioConnected() && node && node != UINT32_MAX;
    toolsDirty = true;
    ILOG_INFO("Horizon: scan start %08x", (unsigned)node);
}

void HorizonView::stopScan(void)
{
    if (scanReq) {
#ifdef HORIZON_PACKET_LINK
        HzScan::flight().close(scanReq);
#endif
        requests.removeRequest(scanReq);
    }
    scanReq = 0;
    scanRunning = false;
    toolsDirty = true;
}

#ifdef HORIZON_PACKET_LINK
void HorizonView::observeScan(uint32_t nowMs)
{
    if (!scanReq || scanAired) return;
    const auto state = HzScan::flight().observe(scanReq, nowMs);
    if (state.phase == HzScan::Flight::Phase::Idle) {
        stopScan(); // admission failed or expired: do not pile on another probe
    } else if (state.phase == HzScan::Flight::Phase::Aired && int32_t(nowMs - state.since) >= 0) {
        scanAired = true;
        ++scanCount;
        scanNextMs = state.since + kScanIntervalMs;
        toolsDirty = true;
    }
}
#endif

void HorizonView::startTrace(uint32_t node)
{
    cancelRadioTools();
    toolsDirty = true;
    traceNode = node;
    traceGot = false;
    traceFail = false;
    trace = GmTraceResult();
    if (!controller || !radioConnected() || !node || node == UINT32_MAX) {
        traceFail = true;
        return;
    }
    traceReq = requests.addRequest(node, ResponseHandler::TraceRouteRequest, nullptr, nullptr);
    if (!traceReq) {
        traceFail = true;
        return;
    }
    traceStartMs = millis();
    traceRunning = true;
    controller->traceRoute(node, nodeChannel(node), nodeHopLimit(node), traceReq);
    ILOG_INFO("Horizon: trace start %08x", (unsigned)node);
}

void HorizonView::stopTrace(void)
{
    if (traceReq)
        requests.removeRequest(traceReq);
    traceReq = 0;
    traceRunning = false;
    toolsDirty = true;
}

uint32_t HorizonView::traceSecondsLeft() const
{
    const uint32_t elapsed = millis() - traceStartMs;
    return elapsed >= kTraceTimeoutMs ? 0 : (kTraceTimeoutMs - elapsed + 999) / 1000;
}

void HorizonView::pollTools()
{
    // Same clock as sentMs, traceStartMs and incoming map fragments, even
    // on targets whose LVGL tick starts at a different time.
    const uint32_t nowMs = millis();
    if ((scanRunning || traceRunning) && (!controller || !radioConnected()))
        cancelRadioTools();
#ifdef HORIZON_PACKET_LINK
    observeScan(nowMs);
    const bool waitingForTx = scanReq && !scanAired;
#else
    const bool waitingForTx = false; // external UART does not expose TX start
#endif
    if (scanRunning && !waitingForTx && int32_t(nowMs - scanNextMs) >= 0) {
        // The last request owns the same response window as the first.
        if (scanCount >= scanWant) {
            stopScan();
        } else {
            if (scanReq) {
#ifdef HORIZON_PACKET_LINK
                HzScan::flight().close(scanReq);
#endif
                requests.removeRequest(scanReq);
            }
            scanReq = requests.addRequest(scanNode, ResponseHandler::PositionRequest, nullptr, nullptr);
            if (!scanReq) {
                stopScan();
            } else {
#ifdef HORIZON_PACKET_LINK
                scanAired = false;
                auto &flight = HzScan::flight();
                if (!flight.open(scanReq, scanNode, nowMs)) {
                    stopScan();
                } else {
                    const bool accepted = controller->requestPosition(scanNode, nodeChannel(scanNode), scanReq);
                    flight.submitted(accepted);
                    if (!accepted) stopScan();
                }
#else
                ++scanCount;
                scanNextMs = nowMs + kScanIntervalMs;
                toolsDirty = true;
                controller->requestPosition(scanNode, nodeChannel(scanNode), scanReq);
#endif
            }
        }
    }
    if (traceRunning && nowMs - traceStartMs >= kTraceTimeoutMs) {
        traceFail = true;
        stopTrace();
    }
    if (!poiRx_.empty()) purgePoiRx(nowMs);
    poiRefresh.expire(nowMs);
    expirePendingTexts(nowMs);
    // Сохраняем отметки ACK вместе. Полная перезапись нужна при заполнении индекса,
    // не чаще раза в 10 с, чтобы не вешать интерфейс на каждой доставке.
    if (store.takeRewritePending()) {
        if (nowMs - lastMsgRewriteMs >= 10000) {
            store.flushDeliveryUpdates();
            lastMsgRewriteMs = nowMs;
        } else {
            store.setRewritePending(); // попробуем на следующем тике
        }
    }
}

void HorizonView::handleResponse(uint32_t from, uint32_t id, const meshtastic_Routing &routing,
                                 const meshtastic_MeshPacket &p)
{
    (void)p;
    if (traceRunning && id == traceReq) {
        // Ошибка доставки - маршрут не построить. Чистый ACK игнорируем:
        // следом придёт RouteDiscovery.
        if (routing.which_variant == meshtastic_Routing_error_reason_tag &&
            routing.error_reason != meshtastic_Routing_Error_NONE) {
            traceFail = true;
            traceRunning = false;
            requests.removeRequest(id);
            traceReq = 0;
            toolsDirty = true;
        }
        return;
    }
    handleTextDelivery(from, id, routing);
}

void HorizonView::expirePendingTexts(uint32_t nowMs)
{
    // An evicted conversation may still have an archive tracking slot.
    for (auto it = pendingTexts.begin(); it != pendingTexts.end();) {
        if (nowMs - it->sentMs < 60000) {
            ++it;
            continue;
        }
        if (store.expireText(it->reqId)) msgsDirty = true;
        requests.removeRequest(it->reqId);
        it = pendingTexts.erase(it);
    }
}

void HorizonView::handleTextDelivery(uint32_t from, uint32_t id, const meshtastic_Routing &routing)
{
    if (routing.which_variant != meshtastic_Routing_error_reason_tag ||
        requests.findRequest(id).type != ResponseHandler::TextMessageRequest)
        return;
    const bool ok = routing.error_reason == meshtastic_Routing_Error_NONE;
    for (auto it = pendingTexts.begin(); it != pendingTexts.end(); ++it) {
        if (it->reqId != id) continue;
        if (from == ownNode || from != it->peer) {
            // A local route failure can precede a late ACK. Keep waiting
            // for the addressed peer, and ignore unrelated replies.
            return;
        }
        if (store.markTextDelivered(id, ok)) msgsDirty = true;
        pendingTexts.erase(it);
        break;
    }
    // A broadcast's implicit ACK is local. Retire only the bookkeeping
    // request. A pending DM above still needs the addressed peer's ACK.
    requests.removeRequest(id);
}

void HorizonView::handleResponse(uint32_t from, uint32_t id, const meshtastic_RouteDiscovery &route)
{
    // RX runs before the slow UI tick that retires timed-out requests.
    if (!traceRunning || id != traceReq || from != traceNode ||
        uint32_t(millis() - traceStartMs) >= kTraceTimeoutMs)
        return;
    trace = GmTraceResult();
    trace.valid = true;
    trace.fwdN = route.route_count > 8 ? 8 : (uint8_t)route.route_count;
    for (uint8_t i = 0; i < trace.fwdN; i++)
        trace.fwd[i] = route.route[i];
    trace.backN = route.route_back_count > 8 ? 8 : (uint8_t)route.route_back_count;
    for (uint8_t i = 0; i < trace.backN; i++)
        trace.back[i] = route.route_back[i];
    traceGot = true;
    traceRunning = false;
    requests.removeRequest(id);
    traceReq = 0;
    toolsDirty = true;
    ILOG_INFO("Horizon: trace reply fwd=%u back=%u", trace.fwdN, trace.backN);
}

void HorizonView::handlePositionResponse(uint32_t from, uint32_t request_id, int32_t rx_rssi, float rx_snr,
                                         bool isNeighbor)
{
    if (!scanRunning || !request_id || request_id != scanReq || from != scanNode) return;
    const uint32_t nowMs = millis();
#ifdef HORIZON_PACKET_LINK
    observeScan(nowMs); // RX may beat the first UI tick after TX
    if (!scanRunning || !scanAired) return;
#endif
    if (int32_t(nowMs - scanNextMs) >= 0) return;
#ifdef HORIZON_PACKET_LINK
    HzScan::flight().close(request_id);
#endif
    scanRssi = rx_rssi;
    scanSnr = rx_snr;
    scanDirect = isNeighbor;
    scanGot = true;
    requests.removeRequest(request_id);
    scanReq = 0;
    if (scanCount >= scanWant) scanRunning = false;
    toolsDirty = true;
}

#endif // HORIZON_UI
