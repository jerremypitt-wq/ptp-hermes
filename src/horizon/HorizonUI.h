#pragma once
#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Горизонт» - интерфейс на LVGL: меню-плитки, чаты, контакты, досье, настройки.

#ifdef HORIZON_UI

#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
#include <Arduino.h> // раньше lvgl.h: IRAM_ATTR для LV_ATTRIBUTE_FAST_MEM
#endif

#include "lvgl.h"
#include "horizon/HzWalletLedger.h"
#include "horizon/HzArchivePage.h"
#include "horizon/HzNodeActivity.h"
#include <functional>
#include <stdint.h>
#include <string>
#include <vector>

class HorizonView;

struct GmMapUi; // состояние экрана карты (определено в HorizonMapUI.cpp)

class HorizonUI
{
  public:
    explicit HorizonUI(HorizonView *view);

    void init(void); // построить заставку
    void tick(void); // периодика (вызывать из task_handler)
#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
    bool displayTrialAllowed() const { return current == Screen::MENU && !modal && !kbd; }
#endif
    unsigned diagnosticScreen() const { return static_cast<unsigned>(current); }
    uint32_t diagnosticMaxGap() const { return maxTickGap; }
    void onMessage(uint32_t from, uint32_t to, uint8_t ch, const char *text, uint32_t msgtime);

    void toast(const char *fmt, ...);
    static void fmtTime(uint32_t t, char *out, size_t cap); // HH:MM (публично: тост синхронизации)
    static void fmtDate(uint32_t t, char *out, size_t cap); // DD.MM.YYYY (публично: тост синхронизации)

    // Навигация
    void showMenu(void);
    void showProfileRestart(uint32_t seconds);
    void showChatChannel(uint8_t ch, int role = -1);
    void showChatDm(uint32_t peer);
    void showContacts(void);
    void showOpenChats(void);
    void showDossier(void);
    void showWallet(void);
    void showSettings(void);
    void showMaster(void); // раздел мастера (вход по PIN из настроек)
    void askLanguage(void); // пункт «Язык устройства»: русский / English
    void showMap(void);
    void mapOnNetUpdate(void); // точка прилетела/удалилась: обновить маркеры
    void mapPulseTick(uint32_t now); // волны вокруг точки, к которой перешли
    char pendingMapId[28] = "";      // ждём приёма точки, на которую уже есть ссылка
    bool pendingMapDirect = false;  // входящая личка должна дождаться именно личной копии
    // Точка пришла (или на неё ссылаются в чате): тост с переходом на карту.
    void onMapPoint(const char *id, const char *name, bool preferDirect = false);
    // Открыть карту на точке и подсветить её. Входящая личка ищет мою
    // копию по sourceId, исходящая ссылка/тост - точку по ID.
    void mapOpenPoint(const char *id, bool preferDirect = false);
    static void cbMapChatLink(lv_event_t *e); // тап по ссылке на точку в пузыре

  private:
    enum class Screen : uint8_t {
        BOOT,
        PROFILE_RESTART,
        MENU,
        CHAT,
        CONTACTS,
        CONTACT_CARD,
        OPENCHATS,
        DM_ARCHIVE,
        DOSSIER,
        DOSSIER_EDIT,
        WALLET,
        WALLET_SEND,
        WALLET_SETTINGS,
        WALLET_DETAIL,
        SETTINGS,
        SET_CHANNELS,
        SET_CHANNEL_DETAIL,
        SET_DEVICE,
        SET_DISPLAY,
        SET_PIN,
        SET_LOCK,
        SET_RESET,
        SET_ABOUT,
        SET_TIME,
        SET_SOUND,
        SET_BATTERY,
        SET_TOOLS,
        SET_MASTER,
        TOOL_DETECTOR,
        TOOL_PICK,
        TOOL_SCAN,
        TOOL_ROUTE,
        TOOL_STATS,
        TOOL_LOG,
        MAP,
        MAP_FORM,
        LOCK, // экран запора: без статусбара, только ввод PIN
        GNSS,
    };

    HorizonView *view = nullptr;
    Screen current = Screen::BOOT;
    lv_obj_t *scr = nullptr;
    // Only menu and communication screens use a separately clipped body.
    lv_obj_t *pageRoot();
#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
    lv_obj_t *pageBody = nullptr;
#endif

    // Геометрия
    int16_t W(void);
    int16_t H(void);
    bool isPortrait(void);

    // --- Каркас экрана ---
    void clearScreen(Screen s);
    lv_obj_t *addStatusBar(lv_obj_t *parent); // тонкая верхняя строка
    static const char *profileSectionTitle(const char *id, const char *fallback);
    static const char *chatSectionTitle(int role);
    lv_obj_t *addHomeButton(lv_obj_t *parent, int16_t width, int16_t height);
    void returnHome();
    void confirmChannelRestart(bool home);
    lv_obj_t *addNavHeader(lv_obj_t *parent, const char *title, const char *sub);
    lv_obj_t *addFooterHint(lv_obj_t *parent, const char *text);
    void refreshStatus(void);
    void addNodeStorageNotices(lv_obj_t *parent);
    void maybeShowNodeCapacityNotice(void);
    void maybeShowRadioSaveNotice(void);
    void maybeShowHistorySaveNotice(void);
    void maybeShowConfigSaveNotice(void);
    void maybeShowDmCacheNotice(void);

    lv_obj_t *stTime = nullptr;
    lv_obj_t *stOnline = nullptr;
    lv_obj_t *stUnread = nullptr;
    lv_obj_t *stBatt = nullptr;
    lv_obj_t *stLink = nullptr;
    // Пиктограммы статусбара (только планшет): перекрашиваются в refreshStatus.
    lv_obj_t *stBattIcon = nullptr;
    lv_obj_t *stLinkIcon = nullptr;

    // --- Настройки (двухпанельные на планшете) ---
    // На 7"/5" настройки устроены как чат и инструменты: слева постоянное
    // меню разделов, справа содержимое выбранного. Экран не пересоздаётся
    // при переходе между разделами - statusbar не мигает, меню не «уезжает».
  public:
    enum class SetSel : uint8_t {
        NONE = 0,
        DISPLAY_SETTINGS, // Arduino.h defines DISPLAY as a macro
        TIME,
        SOUND,
        ABOUT,
        DOSSIER,
        MASTER,
        CHANNELS,
        DEVICE,
        BATTERY,
        PIN,
        LOCK,
        RESET,
        TOOLS,
        CHANNEL_DETAIL,
    };
  private:
    SetSel setSel = SetSel::NONE;      // какой раздел показан справа
    lv_obj_t *setNav = nullptr;        // левое меню разделов
    lv_obj_t *setPane = nullptr;       // правая панель
    lv_obj_t *setContent = nullptr;    // тело текущего раздела внутри setPane
    lv_obj_t *setBackRow = nullptr;    // строка «< Назад» внутри раздела
    lv_obj_t *setApplyBtn = nullptr;   // кнопка «Применить» текущего раздела
    uint8_t setChannelKind = 0;        // раздел канала при CHANNEL_DETAIL
    static bool setTwoPane(void);      // двухпанельная раскладка (планшет, альбом)
    void buildLanguageControl(lv_obj_t *body);
    void setNavBuild(void);            // построить левое меню (один раз на экран)
    static void cbSetNav(lv_event_t *e);
    void setNavSelect(SetSel sel, bool restyle = true); // подсветить пункт
    void setNavPrev(void);             // шаг назад по разделам
    lv_obj_t *setBody(bool reserveFooter = false); // тело раздела; 3.5" резервирует место под нижнюю кнопку
    void addSetBackRow(void);          // строка возврата внутри правой панели
    void settingsOpen(SetSel sel);      // открыть раздел (левое меню + правая панель)
    Screen screenFor(SetSel sel);       // экран раздела в однопанельном режиме (3.5")
    void openSetScreen(SetSel sel, const char *title, const char *sub);

    // --- Заставка ---
    std::vector<uint8_t> bootLogoPixels;
    lv_image_dsc_t bootLogoImage{};
    void showBoot(void);
    lv_obj_t *bootBar = nullptr;
    lv_obj_t *bootStatus = nullptr;
    uint32_t bootMs = 0;

    // --- Меню ---
    void buildMenu(void);
    void showGnss();
    void refreshGnss();
    void pollGnss(uint32_t now);
    static void cbGnss(lv_event_t *event);
    enum class GnssPage : uint8_t { Main, Preferences, Stream, Satellites };
    GnssPage gpsPage = GnssPage::Main;
    bool gpsRemembered = false, gpsAuto = true, gpsPaused = false;
    uint32_t gpsRefreshMs = 1000, gpsPainted = 0;
    lv_obj_t *gpsTitle = nullptr, *gpsText = nullptr;
    lv_obj_t *gpsButtons[3] = {}, *gpsLabels[3] = {};
    lv_obj_t *menuBadges[7] = {nullptr};
    void refreshMenuBadges(void);

    // --- Чат ---
    bool chatIsChannel = true;
    int8_t chatRole = -1;
    uint8_t chatCh = 0;
    uint32_t chatPeer = 0;
    int16_t chatPaneX(void) const;
    void buildChat(void);
    void rebuildChatList(void);
    // Левая панель чата (только планшет): каналы и личные диалоги.
    void buildChatNav(int16_t top);
    static void cbChatNav(lv_event_t *e);
    static void cbChatNavDm(lv_event_t *e);
    void appendChatBubble(uint32_t from, const char *text, uint32_t time, bool outgoing, bool failed = false,
                          bool deferLayout = false, bool unknown = false);
    void sendChatInput(void);
    lv_obj_t *chatList = nullptr;
    lv_obj_t *chatInput = nullptr;
    lv_obj_t *chatSub = nullptr;
    lv_obj_t *chatSendBtn = nullptr;

    // --- Контакты ---
    // Фильтр списка: 0 - все, 1 - в сети, 2 - подразделение, 3 - избранное.
    uint8_t contactsFilter = 0;
    uint32_t cardNode = 0; // узел, открытый в карточке контакта
    bool cardInline = false; // карточка - правая панель «Контактов», а не отдельный экран
    lv_obj_t *contactPane = nullptr; // правая панель двухпанельных контактов
    bool mapPickMode = false;  // контакты открыты выбором получателя точки
    uint32_t mapPickPeer = 0;  // выбранный получатель (форма точки)
    void buildContacts(void);
    void rebuildContactsList(void);
    struct ContactRow {
        uint32_t id, lh;
        bool fav;
        bool signal = false;
        float snr = 0;
        lv_obj_t *timeLabel = nullptr;
    };
    std::vector<ContactRow> contactRows;
    HzContactRefresh rowTextRefresh, cardRefresh;
    lv_obj_t *cardHeard = nullptr;
    lv_obj_t *cardSnr = nullptr;
    void refreshContactTimes(const HzNodeActivity &activity, bool changed);
    void showContactCard(uint32_t node);
    void buildContactCard(void);
    void buildContactCardInto(lv_obj_t *parent, uint32_t node); // карточка в панель или на экран
    lv_obj_t *contactsList = nullptr;
    lv_obj_t *contactsFavLabel = nullptr; // подпись кнопки избранного со счётчиком

    // --- Открытые чаты ---
    void buildOpenChats(void);
    void openArchive(uint32_t peer, uint32_t cursor = 0, bool reverse = false);
    void pollArchive();
    HzArchivePage archive;
    lv_obj_t *archiveList = nullptr;
    uint32_t archiveDirectoryCursor = 0;
    bool archiveDirectoryReverse = false;

    // --- Кошелёк ---
    void buildWallet(void);
    lv_obj_t *walletScreenBody(Screen screen, const char *title);
    void buildWalletTransfer(uint32_t contact = 0);
    void pollWalletDiscovery(uint32_t now);
    bool walletWasAsleep = false;
    uint8_t walletSearchTries = 0;
    uint32_t walletSearchAt = 0;
    uint32_t walletListMs = 0;
    uint32_t walletContact = 0;
    uint32_t walletMissingPeer = 0; // discovery only, never a transfer target
    void buildWalletSettings();
    void buildWalletDetail(const HzWallet::Entry &entry);
    void setUserPin(std::function<void()> onSaved);
    void updateWalletHistory();
    void updateWalletRecipients();
    void updateWalletBalance();
    void saveWalletToggle(lv_event_t *event, bool notifications);
    lv_obj_t *walletBody = nullptr;
    lv_obj_t *walletAvailableLabel = nullptr;
    lv_obj_t *walletReservedLabel = nullptr;
    uint64_t walletDisplaySequence = 0;
    const char *walletDisplayStatus = nullptr;
    lv_obj_t *walletHistoryRows = nullptr;
    lv_obj_t *walletHistoryPage = nullptr;
    size_t walletHistoryOffset = 0;
    std::vector<uint32_t> walletPeers;
    lv_obj_t *walletRecipient = nullptr;
    lv_obj_t *walletAmount = nullptr;
    lv_obj_t *walletComment = nullptr;
    std::vector<HzWallet::Entry> walletVisibleHistory;

    // --- Досье ---
    void buildDossier(void);
    void buildDossierEdit(void);
    lv_obj_t *editName = nullptr;
    lv_obj_t *editCall = nullptr;
    lv_obj_t *editRank = nullptr;
    lv_obj_t *editGroup = nullptr;
    void saveDossier(void);

    // --- Настройки ---
    void buildSettings(void);
    void buildSetChannels(void);
    void buildSetChannelDetail(void);
    void buildSetDevice(void);
    void buildSetDisplay(void);
    void buildSetPin(void);
    lv_obj_t *lockTimeoutControls = nullptr;
    void buildSetLock(void); // запор экрана: PIN пользователя и таймаут
    void buildSetReset(void);
    bool canResetWalletDependencies();
    bool wipeLocalData(bool full); // сброс локального: конфиг+чаты (+досье при full)
    void buildSetAbout(void);
    void buildSetTime(void);
    void buildSetSound(void);
    void buildSetBattery(void);
    void refreshVbatInfo(int scale); // строка замера под ползунком калибровки
    void buildSetTools(void);
    lv_obj_t *ensureToolNav(void); // двухпанельная обвязка инструментов (планшет)
    void buildSetMaster(void);

    // --- Инструменты Mesh ---
    void buildToolDetector(void);
    void buildToolPick(void); // выбор узла для сканера/маршрута (toolPickMode)
    void buildToolScan(void);
    void buildToolRoute(void);
    void buildToolStats(void);
    void buildToolLog(void);
    void refreshTools(void); // тик-обновление открытого инструмента
    static bool fingerDown(void); // палец сейчас на экране (опрос indev напрямую, не get_act)
    static uint32_t nowMs(void); // lv_tick_get (единые часы UI)
    void beginToolScreen(Screen screen, const char *title, const char *subtitle);
    lv_obj_t *toolBody(void); // тело экрана инструмента (под шапкой)
    void refreshDetector(void);
    void refreshScan(void);
    void refreshRoute(void);
    void refreshStats(void);
    void refreshLog(void);

    lv_obj_t *rowButton(lv_obj_t *parent, const char *title, const char *sub, int id);
    lv_obj_t *sectionLabel(lv_obj_t *parent, const char *text);
    lv_obj_t *channelDropdown(lv_obj_t *parent, uint8_t selected);
    lv_obj_t *simpleKeyDropdown(lv_obj_t *parent, uint8_t selected);

    // состояние экранов настроек
    lv_obj_t *setRegion = nullptr;
    lv_obj_t *setPreset = nullptr;
    lv_obj_t *setHops = nullptr;
    lv_obj_t *setRole = nullptr;
    lv_obj_t *setTx = nullptr;
    lv_obj_t *setBrightness = nullptr;
    lv_obj_t *setBrightnessVal = nullptr;
    lv_obj_t *setTimeout = nullptr;
    lv_obj_t *setOrientation = nullptr;
    lv_obj_t *setTheme = nullptr;
    lv_obj_t *setVbatScale = nullptr;
    lv_obj_t *setVbatInfo = nullptr;
    // Детали канала: 0=общий, 1=групповой, 2=объявления
    uint8_t setDetailKind = 0;
    lv_obj_t *setDetailCh = nullptr;
    lv_obj_t *setDetailName = nullptr;
    lv_obj_t *setDetailKey = nullptr;
    bool displayDirty = false;
    bool dossierReturnToSettings = false; // 3.5-inch Settings -> Dossier back-stack
    // Каналы: были ли реальные изменения имени/ключа на радио с момента
    // последнего вопроса про перезагрузку (спрашиваем только на выходе).
    bool channelsDirty = false;
    lv_obj_t *pinOld = nullptr;
    lv_obj_t *pinNew1 = nullptr;
    lv_obj_t *pinNew2 = nullptr;
    // Время: черновик часов/минут + указатели экрана
    int timeH = 12;
    int timeM = 0;
    int timeD = 1;
    int timeMo = 1;
    int timeY = 2026;
    lv_obj_t *timeHVal = nullptr;
    lv_obj_t *timeMVal = nullptr;
    lv_obj_t *timeDVal = nullptr;
    lv_obj_t *timeMoVal = nullptr;
    lv_obj_t *timeYVal = nullptr;
    lv_obj_t *timeCur = nullptr;
    uint32_t lastTimeSaveMs = 0;
    // Инструменты Mesh: состояние экранов
    uint8_t toolPickMode = 0; // 0 - сканер, 1 - маршрут
    // Инструменты Mesh: на планшете меню слева, содержимое справа.
    lv_obj_t *toolNav = nullptr;  // левая панель со списком инструментов
    lv_obj_t *toolPane = nullptr; // правая панель с выбранным инструментом
    uint8_t toolSel = 0;          // выбранный пункт (подсветка)
    lv_obj_t *detList = nullptr;
    lv_obj_t *detSub = nullptr;
    lv_obj_t *scanBig = nullptr;
    lv_obj_t *scanPct = nullptr;
    lv_obj_t *scanProg = nullptr;
    lv_obj_t *routeStatus = nullptr;
    lv_obj_t *routeBox = nullptr;
    lv_obj_t *statsList = nullptr;
    lv_obj_t *statsSub = nullptr;
    lv_obj_t *logList = nullptr;
    // --- Карта ---
    GmMapUi *mapUi = nullptr; // состояние (буферы живут между MAP и MAP_FORM)
    void buildMap(void);
    void buildEmptyMap();
    void buildMapForm(void);
    void mapDropWidgets(void); // занулить указатели виджетов (экрана больше нет)
    void mapCleanup(void);     // освободить буферы и состояние
    bool mapSelectTab(uint8_t id); // проверить файл, сменить состояние до пересборки
    void mapShowTabPanel(void);
    void mapRefreshMarkers(void);
    void mapTap(int lx, int ly); // тап по виду (координаты вида, px)
    void mapOpenPopup(const char *id);
    void mapClosePopup(void);
    void mapSaveForm(void);
    void mapSyncFormRows(void); // строки формы следуют за списками (из tick)
    void mapPlaceTag(void); // бирка с именем выбранной точки
    void mapToggleFilter(void);
    void mapBuildFilterPanel(void);

    // --- Тост ---
    lv_obj_t *toastBtn = nullptr;
    lv_obj_t *toastLabel = nullptr;
    uint32_t toastUntil = 0;
    char sleepToast[220]{};
    void showToastText(const char *buf);
    bool toastIsChannel = true;
    char toastMapId[28] = ""; // тост-переход на точку карты
    bool toastMapDirect = false;
    uint8_t toastCh = 0;
    uint32_t toastPeer = 0;
    bool toastHasTarget = false;

    // --- Модальные окна ---
    lv_obj_t *modal = nullptr;
    void closeModal(void);
    // PIN-диалог
    std::string pinEntry;
    lv_obj_t *pinDots = nullptr;
    std::function<void(void)> pinOk;
    std::function<void(const std::string &)> pinVerified;
    // true - принимаем и PIN пользователя (разблокировка); false - только
    // мастер-PIN (досье, сбросы, Мастер). После пяти промахов ввод замирает
    // на 30 с: перебор четырёх цифр иначе занимает минуту.
    bool pinAllowUser = false;
    bool pinSubmitMode = false; // диалог спрашивает НОВЫЙ PIN, а не проверяет
    uint8_t pinMaxLength = 4;
    uint8_t pinFailures = 0;
    uint32_t pinBlockedUntil = 0;
    std::function<void(std::string)> pinSubmit;
    void askPin(const char *prompt, std::function<void(void)> onOk, bool allowUser = false,
                std::function<void(const std::string &)> onVerified = nullptr);
    void askPinEntry(const char *prompt, std::function<void(std::string)> onSubmit);
    void pinPress(const char *key);
    void pinMaskRefresh(void);

    // --- Запор экрана ---
    // Отдельно от таймаута подсветки: экран гаснет сам, а запор ставим
    // позже и только если владелец его включил.
    uint32_t lastTouchMs = 0;
    void showLock(void);
    void buildLock(void);
    // Подтверждение
    std::function<void(void)> confirmOk;
    std::function<void(void)> confirmCancel;
    void askConfirm(const char *text, const char *okLabel, std::function<void(void)> onOk,
                    std::function<void(void)> onCancel = nullptr, const char *cancelLabel = "Отмена");

    // --- Экранная клавиатура (своя, RU/EN/123) ---
    lv_obj_t *kbd = nullptr;       // панель с матрицей
    lv_obj_t *kbdMatrix = nullptr; // buttonmatrix
    lv_obj_t *kbdTarget = nullptr; // textarea
    uint8_t kbdLayout = 1;         // 0=EN 1=RU 2=123 (по умолчанию RU)
    uint8_t kbdPrevAlpha = 1;      // куда возвращает АБВ (0=EN 1=RU)
    bool kbdShift = false;         // Shift разового действия (только EN/RU)
    bool kbdCaps = false;          // CapsLock: двойной тап по Аа (сброс - тап по Аа)
    uint32_t kbdAaLastMs = 0;      // время последнего тапа по Аа (детект двойного)
    static constexpr uint32_t kKbdDoubleTapMs = 400; // окно двойного тапа, мс
    bool kbdSuppressClick = false; // долгое нажатие уже вставило символ
    void kbdShow(lv_obj_t *ta);
    void kbdHide(void);
    bool kbdVisible(void) const;
    void kbdSetLayout(uint8_t layout);
    void kbdPress(const char *txt);

    // --- Охранник сна: съедает первое нажатие после засыпания ---
    void showSleepGuard(void);
    void hideSleepGuard(void);

    // --- Утилиты ---
    void formatSender(uint32_t node, char *out, size_t cap); // «позывной, ранг» или имя узла
    static void fmtLastHeard(uint32_t ref, uint32_t lh, char *out, size_t cap);
    uint32_t visibleUnread(void);

    // tick-состояние
    uint32_t lastTickMs = 0;
    uint32_t maxTickGap = 0;
    uint32_t transitionStart = 0;
    bool transitionPending = false;
    bool refreshAfterSleep = false;
    bool mapNetDirty = false; // collapse incoming updates until the map is visible
    uint32_t lastSlowMs = 0;
    bool nodeCapacityNoticeShown = false;  // переполнение кэша экрана
    bool radioCapacityNoticeShown = false; // отдельный отказ приёма новых узлов радио
    bool historySaveNoticeShown = false;
    bool configSaveNoticeShown = false;
    bool dmCacheNoticeShown = false;
    bool radioSaveNoticeShown = false;     // ошибки базы/записи радио за текущую загрузку
    uint32_t lastContactsMs = 0;
    HzContactRefresh contactsRefresh;
    uint32_t lastDetectorMs = 0;
    uint32_t chatRevShown = 0; // ревизия открытого диалога, отрисованная в списке
    uint32_t openRevShown = 0; // ревизия личек, отрисованная в открытых чатах

    // статические колбэки LVGL
    lv_obj_t *profileRestartLabel = nullptr;
    static void cbTile(lv_event_t *e);
    static void cbBack(lv_event_t *e);
    static void cbMasterRow(lv_event_t *e);
    static void cbRow(lv_event_t *e);
    static void cbSend(lv_event_t *e);
    static void cbInputFocus(lv_event_t *e);
    static void cbKbd(lv_event_t *e);
    static void cbKbdLong(lv_event_t *e);
    static void cbToast(lv_event_t *e);
    static void cbPinBtn(lv_event_t *e);
    static void cbConfirmOk(lv_event_t *e);
    static void cbConfirmCancel(lv_event_t *e);
    static void cbModalBlock(lv_event_t *e);
    static void cbContact(lv_event_t *e);
    static void cbContactGo(lv_event_t *e); // кнопка ">" в строке контакта
    static void cbCardWrite(lv_event_t *e);
    static void cbCardFav(lv_event_t *e);
    static void cbOpenChat(lv_event_t *e);
    static void cbDossierEdit(lv_event_t *e);
    static void cbDossierSave(lv_event_t *e);
    static void cbSetChannelPick(lv_event_t *e);
    static void cbSetApplyChannelDetail(lv_event_t *e);
    static void cbSetApplyDevice(lv_event_t *e);
    static void cbSetApplyDisplay(lv_event_t *e);
    static void cbMasterPinField(lv_event_t *e);
    static void cbSetApplyPin(lv_event_t *e);
    static void cbLockToggle(lv_event_t *e);
    static void cbLockTimeout(lv_event_t *e);
    static void cbLockSetPin(lv_event_t *e);
    static void cbLockClearPin(lv_event_t *e);
    static void cbSetReset(lv_event_t *e);
    static void cbBrightness(lv_event_t *e);
    static void cbResetBatteryRuntime(lv_event_t *e);
    static void cbVbatScale(lv_event_t *e);
    static void cbSetApplyBattery(lv_event_t *e);
    static void cbThemeChanged(lv_event_t *e);
    static void cbFilter(lv_event_t *e);
    static void cbClearChats(lv_event_t *e);
    static void cbTimeStep(lv_event_t *e);
    static void cbTimeApply(lv_event_t *e);
    static void cbSoundToggle(lv_event_t *e);
    static void cbSoundTest(lv_event_t *e);
    static void cbSoundSet(lv_event_t *e);
    static void cbToolRow(lv_event_t *e);
    static void cbToolPick(lv_event_t *e);
    static void cbToolPickGo(lv_event_t *e); // кнопка ">" в строке выбора узла
    static void cbScanStop(lv_event_t *e);
    static void cbTraceStop(lv_event_t *e);
    static void cbStatsClear(lv_event_t *e);
    static void cbLogClear(lv_event_t *e);
    static void cbMapTouch(lv_event_t *e);
    static void cbMapZoom(lv_event_t *e);
    static void cbMapTabs(lv_event_t *e);
    static void cbMapTabPick(lv_event_t *e);
    static void cbMapPopup(lv_event_t *e);
    static void cbMapFormSave(lv_event_t *e);
    static void cbAreaEdit(lv_event_t *e);
    static void cbAreaTool(lv_event_t *e);
    static void cbMapPeerPick(lv_event_t *e); // строка контакта: выбор получателя
    static void cbMapFilter(lv_event_t *e);
    static void cbMapFilterRow(lv_event_t *e);
    static void cbMapFilterReset(lv_event_t *e);

    HorizonUI(const HorizonUI &) = delete;
    HorizonUI &operator=(const HorizonUI &) = delete;
};

#endif // HORIZON_UI
