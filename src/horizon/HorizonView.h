#pragma once
#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Горизонт» - вид (View) в MVC device-ui: принимает данные от радиомодуля
// через ViewController и отдаёт их интерфейсу HorizonUI.

#ifdef HORIZON_UI

#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
#include <Arduino.h> // раньше lvgl.h: IRAM_ATTR для LV_ATTRIBUTE_FAST_MEM
#endif

#include "graphics/common/MeshtasticView.h"
#include "horizon/HorizonBattery.h"
#include "horizon/HorizonBatteryStats.h"
#include "horizon/HorizonConfig.h"
#include "horizon/HorizonGroupContacts.h"
#include "horizon/HzDossierBeaconGate.h"
#include "horizon/HzContactDiscovery.h"
#include "horizon/HzWalletPresence.h"
#ifdef HORIZON_ENABLE_MESHTASTIC_AUTH_CONTEXT
#include "horizon/HzPendingTextAuth.h"
#endif
#include "horizon/HorizonMap.h"
#include "horizon/HorizonStore.h"
#ifdef HORIZON_PACKET_LINK
#include "horizon/HorizonStorageFault.h"
#endif
#include "horizon/IHzNodeSource.h"
#include "horizon/HzNodeActivity.h"
#include "horizon/HzWalletWire.h"
#include "horizon/HzWalletRetry.h"
#include "horizon/HzWalletUXPolicy.h"
#include "horizon/IHzNodeWriter.h"
#include "horizon/IHzRadioRx.h"
#include "horizon/IHzRadioTx.h"
#include <string>
#include <vector>

class HorizonUI;

// Счётчики UART-трафика панель<-радио (инкрементятся патчем libdeps
// bin/patch_deviceui_uartmon.py; без патча остаются нулями). Монотонные
// 32-бит: чтение из UI при записи из serial-таска безопасно.
extern volatile uint32_t gmUartRxBytes;  // сырых байт с провода
extern volatile uint32_t gmUartRxFrames; // валидных кадров FromRadio

class HorizonView : public MeshtasticView, public IHzRadioRx
{
  public:
    static HorizonView &instance(void);

    void init(IClientBase *client) override;
    void task_handler(void) override;

    // --- MeshtasticView overrides: данные от радиомодуля ---
#ifdef HORIZON_PACKET_LINK
    // Апстримный MeshtasticView (прошивка): плоская сигнатура, device_id у нас
    // всё равно не использовался.
    void setMyInfo(uint32_t nodeNum) override;
#else
    void setMyInfo(uint32_t nodeNum, meshtastic_MyNodeInfo_device_id_t device_id) override;
#endif
    void addOrUpdateNode(uint32_t nodeNum, uint8_t channel, uint32_t lastHeard, eRole role, bool hasKey,
                         bool viaMqtt) override;
    void addOrUpdateNode(uint32_t nodeNum, uint8_t channel, uint32_t lastHeard, const meshtastic_User &cfg) override;
    void updateNode(uint32_t nodeNum, uint8_t channel, const meshtastic_User &cfg) override;
    void updatePosition(uint32_t nodeNum, int32_t lat, int32_t lon, int32_t alt, uint32_t sats,
                        uint32_t precision) override;
#ifdef HORIZON_PACKET_LINK
    // Апстрим шлёт метрики плоским набором (ViewController: node_info и телеметрия):
    // собираем структуру и отдаём рабочему варианту ниже.
    void updateMetrics(uint32_t nodeNum, uint32_t bat_level, float voltage, float chUtil, float airUtil) override;
    void updateMetrics(uint32_t nodeNum, const meshtastic_DeviceMetrics &metrics);
#else
    void updateMetrics(uint32_t nodeNum, const meshtastic_DeviceMetrics &metrics) override;
#endif
    void updateSignalStrength(uint32_t nodeNum, int32_t rssi, float snr) override;
    void updateHopsAway(uint32_t nodeNum, uint8_t hopsAway) override;
    void updateLastHeard(uint32_t nodeNum) override;
    void packetReceived(const meshtastic_MeshPacket &p) override;

    void newMessage(uint32_t from, uint32_t to, uint8_t ch, const char *msg, uint32_t &msgtime,
                    bool restore = false) override;
    void restoreMessage(const LogMessage &msg) override;

    // Нейтральные события приложения. Существующие Meshtastic callbacks
    // переводятся сюда ровно один раз; настройка и ACK пока не отделены.
    void onRadioText(HzRxText &message) override;
    bool onRadioPrivatePayload(const HzRxPrivatePayload &payload) override;
    HzNodeWriteResult onRadioNode(const HzRxNodeUpdate &update) override;
    void onRadioNodeRemoved(uint32_t node) override;
    void onRadioPosition(const HzRxPosition &position) override;
    void onRadioMetrics(const HzRxDeviceMetrics &metrics) override;
    void onRadioSignal(uint32_t node, int32_t rssi, float snr) override;
    void onRadioHops(uint32_t node, uint8_t hops) override;
    void onRadioHeard(uint32_t node) override;

    void removeNode(uint32_t nodeNum) override;
#ifndef HORIZON_PACKET_LINK
    // Только форк: апстримный базовый класс этого метода не объявляет.
    bool hasKnownNodeForPacket(uint32_t nodeNum) const override;
#endif

    void updateChannelConfig(const meshtastic_Channel &ch) override;
    void updateDeviceConfig(const meshtastic_Config_DeviceConfig &cfg) override;
    void updateLoRaConfig(const meshtastic_Config_LoRaConfig &cfg) override;

    void handleResponse(uint32_t from, uint32_t id, const meshtastic_Routing &routing,
                        const meshtastic_MeshPacket &p) override;
    void handleResponse(uint32_t from, uint32_t id, const meshtastic_RouteDiscovery &route) override;
    void handlePositionResponse(uint32_t from, uint32_t request_id, int32_t rx_rssi, float rx_snr,
                                bool isNeighbor) override;

    void updateTime(uint32_t timeVal) override;
    void notifyConnected(const char *info) override;
    void notifyDisconnected(const char *info) override;
    void notifyMessagesRestored(void) override;
    void notifyResync(bool show) override;
    void notifyReboot(bool show) override;
    void notifyShutdown(void) override;

    // --- Инструменты Mesh: лог пакетов ---
    struct GmPacketEntry {
        uint32_t time = 0;
        uint32_t from = 0;
        uint32_t to = 0;
        uint8_t ch = 0;
        uint16_t port = 0;
        uint16_t size = 0;
        int16_t rssi = 0;
        float snr = 0;
    };
    static constexpr size_t kPacketLogMax = 30;
    const std::vector<GmPacketEntry> &packetLog(void) const { return pktLog; }
    void clearPacketLog(void)
    {
        pktLog.clear();
        toolsDirty = true;
    }
    // --- Инструменты Mesh: статистика по узлам ---
    struct GmNodeStats {
        uint32_t node = 0;
        uint16_t txt = 0;
        uint16_t pos = 0;
        uint16_t inf = 0;
        uint16_t trc = 0;
        uint16_t tel = 0;
        uint16_t nbr = 0;
        uint32_t sum = 0;
    };
    std::vector<GmNodeStats> nodeStatsSorted(void) const;
    void clearNodeStats(void);
    uint32_t statsTotal(void) const { return statsTotal_; }
    // --- Инструменты Mesh: сканер сигналов (состояние читает интерфейс) ---
    bool scanRunning = false;
    uint32_t scanNode = 0;
    uint8_t scanCount = 0; // отправлено замеров
    uint8_t scanWant = 8;  // всего замеров
    bool scanGot = false;  // был хоть один ответ
    int32_t scanRssi = 0;
    float scanSnr = 0;
    bool scanDirect = false; // ответ пришёл напрямую (сосед)
    void startScan(uint32_t node);
    void stopScan(void);
    // --- Инструменты Mesh: трассировка маршрута ---
    struct GmTraceResult {
        bool valid = false;
        uint32_t fwd[8] = {0};
        uint8_t fwdN = 0;
        uint32_t back[8] = {0};
        uint8_t backN = 0;
    };
    bool traceRunning = false;
    uint32_t traceNode = 0;
    uint32_t traceStartMs = 0;
    bool traceGot = false;
    bool traceFail = false;
    GmTraceResult trace;
    void startTrace(uint32_t node);
    void stopTrace(void);
    uint32_t traceSecondsLeft() const;
    void pollTools(); // темп сканера + таймаут маршрута (из UI tick)
    bool takeToolsDirty(void);

    // --- Доступ для интерфейса ---
    HorizonStore &getStore(void) { return store; }
    bool findNode(uint32_t id, HzNodeInfo &out) const
    {
        if (nodeSource)
            return nodeSource->findNode(id, out);
        out = HzNodeInfo{};
        return false;
    }
    // Без копии всей базы и без выделения памяти. Посетитель синхронный;
    // нельзя изменять/удалять узлы во время обхода.
    template <typename Visitor> void forEachNode(const Visitor &visitor) const
    {
        if (nodeSource) {
            nodeSource->visitNodes(&visitor, [](const void *context, const HzNodeInfo &node) {
                (*static_cast<const Visitor *>(context))(node);
            });
        }
    }
    HorizonUI *getUI(void) { return ui; }
    // Очистить вторую копию журнала, принадлежащую радиостеку.
    bool canClearHistory() const { return radioTx && messagesRestored; }
    bool clearTransportHistory(void);

    // Текущее время: между синхронизациями идёт по millis() от последней
    // известной метки (RTC на плате нет - это стандартный подход для ESP32).
    uint32_t getActTime(void) const;
    bool timeUncertain(void) const { return timeStale; } // время стоит со выключения, сеть ещё не уточнила
    void persistTime(bool periodic = false);             // сохранить actTime в /horizon.time (если валидно)
    void setManualTime(uint32_t epoch); // ручная установка времени из настроек
    // Жив ли радиомодуль: открытого UART мало (Serial-клиент считает себя
    // подключённым сразу после init), доказательство - пришедший my_info.
    // Без этого индикатор MESH врёт при мёртвой линии панель-радио.
    bool radioConnected(void) const { return connected && ownNode != 0 && ownNode == lastReportedNode; }
    const char *requestWalletTransfer(uint32_t peer, uint64_t amount, const char *pin, const HzWallet::Comment &comment, bool &accepted);
    int myBattery(void) const { return measuredBattery >= 0 ? measuredBattery : (radioBatteryValid ? battery : -1); } // -1 - неизвестно
    void pollBattery(uint32_t nowMs);             // опрос делителя (из task_handler)
    int batteryMv(void) const;
    bool fuelPresent(void) const;
    int fuelPercent(void) const;
    // Наблюдения за батареей (см. HorizonBatteryStats.h) и причина загрузки -
    // для экрана «О приборе». Показываем код рядом с названием: по одному
    // слову не отличить «сторож задачи» от «сторож прерываний».
    GmDeviceRuntime &deviceRuntime(void) { return uptime; }
    int resetReasonCode(void) const { return lastResetReason; }
    const char *resetReasonName(void) const;
    int batteryRawMv(void) const { return vbat.rawMv; }
    int batteryPin(void) const { return vbat.pin; }

    bool bootReady(void) const; // можно уходить с заставки

    // Имена узлов
    const char *nodeLongName(uint32_t nodeNum) const;
    const char *nodeShortName(uint32_t nodeNum) const;
    // Единое отображаемое имя узла везде в интерфейсе: позывной из досье,
    // иначе длинное имя, иначе короткое, иначе «!abcd».
    const char *displayName(uint32_t nodeNum) const;
    HzNodeActivity nodeActivity() const;
    uint32_t onlineCount(void) const;
    uint32_t nodeCount(void) const;
    // Во время этой загрузки хотя бы одну новую запись не удалось добавить
    // из-за лимита/отсутствия безопасной жертвы. Флаг не означает, что кэш
    // до сих пор полон: пропущенные обновления могли не повториться.
    bool nodeAdmissionBlocked(void) const { return nodeAdmissionBlocked_; }
    // Независимый отказ радио при заполнении его базы или нехватке памяти.
    bool radioAdmissionBlocked(void) const
    {
#ifdef HORIZON_PACKET_LINK
        return HorizonStorageFault::radioAdmissionBlocked();
#else
        return false;
#endif
    }
    // Отдельные ошибки загрузки/записи встроенного радио за эту загрузку.
    // Другие ошибки ФС и внешнего радио здесь не обнаруживаются.
    bool radioSaveFailed(void) const
    {
#ifdef HORIZON_PACKET_LINK
        return HorizonStorageFault::radioSaveFailed();
#else
        return false;
#endif
    }
    // Подтверждение декодированным пакетом локального канала подразделения.
    void refreshGroupContacts(void);
    const char *requestContactRefresh(); // nullptr when submitted to the radio
    bool isGroupContact(uint32_t node) const { return groupContacts.contains(node); }

    // Каналы радиомодуля
    const meshtastic_Channel *radioChannel(uint8_t idx) const;
    const char *channelLabel(uint8_t idx) const; // имя или "Канал N"
    bool channelIsLocked(uint8_t idx) const;     // есть PSK

    bool hasLoRaConfig(void) const { return gotLoRa; }
    bool hasDeviceConfig(void) const { return gotDevice; }
    const meshtastic_Config_LoRaConfig &loraConfig(void) const { return lora; }
    const meshtastic_Config_DeviceConfig &deviceConfig(void) const { return device; }

    // Флаги изменений для перерисовки
    bool takeNodesDirty(void);
    bool takeMsgsDirty(void);
    void pokeNodesDirty(void) { nodesDirty = true; } // вернуть флаг (пропуск под пальцем)
    void pokeMsgsDirty(void) { msgsDirty = true; }
    bool takeChannelsDirty(void);
    void markMsgsDirty(void) { msgsDirty = true; }

    // --- Действия (интерфейс -> радиомодуль) ---
    void sendChannelMessage(uint8_t ch, const char *text);
    HzTxResult sendChannelRaw(uint8_t ch, const char *text, bool track = true); // без локальной истории (маяки)
    void announceDossier(bool includeWallet = true);                        // стабильный профильный маяк в общий канал
    // --- Карта: точки (см. docs/MAP.md) ---
    GmMapStore &getMapStore(void) { return mapStore; }
    bool mapAllocId(char *out, size_t cap); // новый ID <node>-<seq> (false = нет своего номера)
    bool mapRequestRefresh();
    bool mapCanPublish() const;
    bool mapPublishChanges();
    bool mapCommitLocal(GmPoi &p, bool own);
    bool mapSendPoint(const GmPoi &p, uint32_t to = 0xFFFFFFFFu, uint8_t *refreshPart = nullptr); // точка (to = узел для лички)
    bool mapSendPointDm(const GmPoi &p, uint32_t peer); // точка в личку (канал подставит сам)
    uint8_t mapDmChannel(uint32_t peer) const { return nodeChannel(peer); }
    bool mapSendDmRaw(uint32_t peer, uint8_t ch, const char *text); // сырой текст в личку (без истории)
    bool mapSendDelete(const char *id, uint8_t ch); // разослать удаление
    bool mapSendDeleteDm(const char *id, uint32_t peer); // удаление в личку
    bool mapDeletePoint(const char *id);    // стереть локально + разослать (shared)
    void sendDirectMessage(uint32_t peer, const char *text);
    void broadcastTimeSync(void); // Мастер: разослать время сети (PRIVATE_APP)
    void cancelDossierOwner(void);
    void syncDossierOwner(void);
    bool isWalletRecipient(uint32_t node) const;
    const char *walletProbeStatus() const;
    std::vector<uint32_t> walletRecipientNodes(void) const;
    const char *walletCallsign(uint32_t node) const;
    void announceWalletPresence(bool discover = false);
    // simpleKey: 0=без ключа, 1=default, 2..11=simple1..10, 0xFF=не менять
    bool applyChannelSettings(uint8_t idx, const char *name, uint8_t simpleKey);
    void applyLoRaConfig(int region, int preset, uint32_t hopLimit, bool txEnabled);
    void applyDeviceRole(int role);
    // Прошивочный зуммер выкл: GPIO8 принадлежит панели (тон - наш).
    // Раз в загрузку, только вкус прошивки (HORIZON_PACKET_LINK).
    void silenceFirmwareBuzzer(void);
    // Владелец радио из досье без лишних вопросов (раз в загрузку).
    void pushOwnerFromDossier(void);
    void rebootNode(void);
    void resetNodeDb(void);
    bool factoryResetNode(void);

  protected:
    HorizonView(const DisplayDriverConfig *cfg, DisplayDriver *driver);

  private:
    static HorizonView *gui;
    friend bool horizonUiConsumedPrivate(const void *);
    bool consumedPrivate_ = false;

    HorizonUI *ui = nullptr;
    // Заимствованы у controller базового вида; чтение и запись должны
    // ссылаться на одну и ту же базу в течение жизни singleton-вида.
    IHzRadioTx *radioTx = nullptr;
    const IHzNodeSource *nodeSource = nullptr;
    IHzNodeWriter *nodeWriter = nullptr;
    HorizonStore store;
    HorizonGroupContacts groupContacts;
#ifdef HORIZON_ENABLE_MESHTASTIC_AUTH_CONTEXT
    HzPendingTextAuth pendingTextAuth;
#endif
    void syncGroupContacts(void);

    meshtastic_Channel radioCh[c_max_channels];
    uint8_t observedGeneralCh = UINT8_MAX;
    bool radioChKnown[c_max_channels] = {false};
    meshtastic_Config_LoRaConfig lora{};
    meshtastic_Config_DeviceConfig device{};
    bool gotLoRa = false;
    bool gotDevice = false;

    uint32_t lastClockBackupMs = 0;
    bool clockBackupValid = false;
    uint32_t actTime = 0;   // последняя известная метка (epoch, UTC)
    uint32_t actTimeMs = 0; // millis() в момент установки метки
    uint32_t clockPositionNode = 0;
    bool timeStale = false; // восстановлено из файла: простой при выключении неизвестен
    void restoreTime();
    void setActTime(uint32_t t); // обновить метку (штампует и millis)
    bool connected = false;
    uint32_t lastReportedNode = 0; // MyInfo for this connection, independent of channel updates
    bool buzzerSilenced = false; // прошивочный зуммер уже гасили в этой загрузке
    bool ownerPushed = false;    // владельца уже толкали в радио в этой загрузке
    int battery = -1; // last known own-node radio estimate
    bool radioBatteryValid = false;
    int measuredBattery = -1; // current local sample, MAX17048 before divider
    GmBatteryState vbat;
    GmDeviceRuntime uptime;
    int lastResetReason = 0;
    uint32_t lastBatteryMs = 0;
    bool batteryProbed = false;
    bool linkStartLogged = false;

    bool nodesDirty = false;
    bool nodeAdmissionBlocked_ = false; // sticky до перезагрузки; не счётчик уникальных узлов
    bool msgsDirty = false;
    bool channelsDirty = false;
    bool toolsDirty = false;

    std::vector<GmPacketEntry> pktLog;
    std::vector<GmNodeStats> nodeStats_;
    uint32_t statsTotal_ = 0;
    uint32_t scanReq = 0;
    uint32_t scanNextMs = 0;
#ifdef HORIZON_PACKET_LINK
    bool scanAired = false;
    void observeScan(uint32_t nowMs);
#endif
    uint32_t traceReq = 0;
    // Личка, ждущая ACK (резолв в handleResponse или по таймауту в pollTools).
    struct GmPendingText {
        uint32_t reqId = 0;
        uint32_t sentMs = 0;
        uint32_t peer = 0;
    };
    void expirePendingTexts(uint32_t nowMs);
    std::vector<GmPendingText> pendingTexts;

    void notePacketTools(const meshtastic_MeshPacket &p); // лог+статистика из packetReceived
    void handleTextDelivery(uint32_t from, uint32_t id, const meshtastic_Routing &routing);

    // Разобрать стабильный маяк досье (canReply=false для восстановленных из истории)
    void handleDossierBeacon(uint32_t from, uint8_t channel, const char *msg, bool canReply);
    void flushDossierBeacon(uint32_t nowMs);
    // --- Карта: точки (см. docs/MAP.md) ---
    GmMapStore mapStore;
    GmPoiRefresh poiRefresh;
    void mapRefreshTick(uint32_t nowMs);
    uint32_t mapScope(uint8_t ch) const;
    bool mapTxReady(uint8_t ch) const;
    bool mapChannelReady(uint8_t ch) const;
    bool mapPeerCan(uint32_t from, uint8_t permission) const;
    void mapSyncControl(uint32_t from,uint8_t ch,const char *control);
    void mapQueueRefresh(uint8_t ch, uint32_t requester, uint32_t mask=0xffffff, bool publishing=false);
    void cancelNetworkProbe();
    void cancelRadioTools();
    void discardRadioCaches(bool networkChanged = true);
    // Сборка многочастевых точек из эфира (шапка - из первой пришедшей части).
    struct GmPoiRx {
        uint32_t from = 0;
        bool refresh = false;
        char id[28] = "";
        uint8_t total = 0;
        uint8_t got = 0;
        uint32_t t0 = 0;
        uint8_t ch = 0;
        // Приём в личку и в эфир - разные доставки одной и той же точки:
        // смешивать их части в одном сборщике нельзя.
        bool direct = false;
        GmPoi head;
        bool have[8] = {false};
        std::string chunks[8];
    };
    std::vector<GmPoiRx> poiRx_;
    void handlePoiBeacon(uint32_t from, uint32_t to, uint8_t ch, const char *msg, bool canNotify);
    void handlePoiDelete(uint32_t from, uint32_t to, uint8_t ch, const char *msg, bool canNotify);
    void purgePoiRx(uint32_t now); // выкинуть несобранные старше таймаута
    bool handleTimeSync(const meshtastic_MeshPacket &p); // адаптер PRIVATE_APP, true = съеден
    void walletRecoverTick(uint32_t nowMs); // восстановление незавершённых переводов по радио
    bool handleTimeSyncPayload(uint32_t from, const uint8_t *payload, size_t len); // GMT1
    uint32_t lastMsgRewriteMs = 0; // троттлинг перезаписи лога после ACK
    HzContactDiscovery contactDiscovery;
    bool contactChannelReady(uint8_t ch) const;
    bool sendContactFrame(uint8_t ch, bool request);
    bool handleContactDiscovery(const HzRxPrivatePayload &payload);
    void contactDiscoveryTick(uint32_t nowMs);
    void recordLiveContact(uint32_t from, uint8_t channel, const HzDossierIdentity::Beacon &beacon);
    HzDossierBeaconGate dossierBeaconGate;
    HzDossierBeaconGate ownerSyncGate;
    uint8_t ownerSyncAttempts = 0;
    void flushDossierOwner(uint32_t nowMs);
    HzPeriodicAnnouncements periodicAnnouncements;
    uint32_t lastWalletRetryMs = 0;
    HzWallet::RetryWindow walletRetryWindow;
    uint32_t lastWalletKeyQueryMs = 0;
    uint32_t walletKeyQueryWaitMs = 0;
    bool walletPeerVerified(uint32_t peer) const;
    void requestWalletKey(uint32_t peer, uint8_t channel, uint32_t now, bool probing);
    HzWallet::RecipientDirectory walletRecipients;
    HzDossierBeaconGate walletPresenceGate;
    bool advertisedWallet = false;
    bool walletDiscoveryRequested = false;
    uint32_t lastWalletDiscoveryMs = 0;
    uint32_t walletDiscoveryReplyAt = 0;
    void flushWalletPresence(uint32_t nowMs);
    struct WalletRequest {
        HzWallet::TxId id{};
        uint32_t peer = 0;
        uint64_t amount = 0;
        uint32_t startedMs = 0;
        uint32_t lastCheckMs = 0;
        HzWallet::Comment comment{};
        uint32_t checkIntervalMs = 0;
        uint32_t lastQueryMs = 0;
        uint8_t keyQueries = 0;
        bool aired = false;
        bool waitingKey = false;
        bool busy = false;
    } walletRequest;
    HzWallet::PinGate walletPinGate;
    bool handleWalletPayload(const HzRxPrivatePayload &payload);
    bool queueWalletPacket(const HzWallet::WirePacket &packet, uint8_t channel);
    size_t walletRetryCursor = 0;
    uint8_t nodeChannel(uint32_t nodeNum) const;
    uint8_t nodeHopLimit(uint32_t nodeNum) const;

    HorizonView(const HorizonView &) = delete;
    HorizonView &operator=(const HorizonView &) = delete;
};

#endif // HORIZON_UI
