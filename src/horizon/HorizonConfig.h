#pragma once
#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Горизонт» - настройки и досье игрока, хранение в /horizon.cfg (LittleFS).
// Формат файла - простые строки key=value в UTF-8.

#ifdef HORIZON_UI

#include <stdint.h>
#include "horizon/HorizonStrings.h"
#include <string>
#include <functional>
#include <vector>

class HorizonConfig
{
  public:
    static constexpr uint8_t kPermAnnouncements = 1u << 0;
    static constexpr uint8_t kPermPoiCreateGlobal = 1u << 1;
    static constexpr uint8_t kPermPoiEditAny = 1u << 2;
    static constexpr uint8_t kPermPoiDeleteAny = 1u << 3;
    static constexpr uint8_t kKnownRankPermissions = 0x0F;

    static constexpr size_t kWalletCurrencyBytes = 65;
    static bool validWalletCurrency(const char *label);
    struct CurrencyForms {
        char few[kWalletCurrencyBytes]{};
        char many[kWalletCurrencyBytes]{};
    };
    static bool parseCurrency(const char *wire, char (&one)[kWalletCurrencyBytes], CurrencyForms &forms);
    char walletCurrency[kWalletCurrencyBytes] = "КР";
    CurrencyForms currencyForms{};
    const char *currencyFor(uint64_t amount) const;
    uint8_t profileSlot = 0xff; // no transferred profile
    uint8_t profileTheme = 0;
    uint32_t profileCrc = 0;
    bool walletAcceptPayments = true;
    bool walletNotifications = true;
    // A profile write commits the settings and its pending ledger operation together.
    char walletProfileOperation[33] = {};
    uint64_t walletProfileBalance = 0;
    uint32_t walletProfileOwner = 0;
    bool walletProfilePending = false;
    bool walletEnabled = false; // profile feature flag; independent of ledger state

    // --- Каналы чатов (индексы 0..7) ---
    uint8_t generalCh = 0;  // общий чат (primary)
    uint8_t groupCh = 1;    // чат подразделения (закрытый)
    uint8_t announceCh = 2; // объявления

    // --- Мастер-пароль (PIN для редактирования досье и опасных действий) ---
    // Новые PIN - ровно 4 цифры; сохранённые ранее 5-8 читаем и принимаем,
    // пока владелец не сменит их сам (иначе он потерял бы доступ к Мастеру).
    char masterPin[9] = "0000";

    // --- Запор экрана ---
    // Отдельный PIN пользователя: 4 цифры, пусто - не задан (тогда запирает
    // только мастер-PIN). Таймаут независим от таймаута подсветки: экран
    // гаснет через минуту, а запор ставим на пять - это разные вещи.
    char userPin[5] = "";
    bool lockEnabled = false;
    uint16_t lockTimeoutSec = 300;

    // --- Экран ---
    uint8_t brightness = 180; // 20..255
    uint16_t timeoutSec = 60; // 0 - никогда
#if defined(HORIZON_PANEL_35)
    static constexpr uint8_t kDefaultOrientation = 1;
#else
    static constexpr uint8_t kDefaultOrientation = 0;
#endif
    uint8_t orientation = kDefaultOrientation;  // 0 - альбомная, 1 - книжная (применяется после перезагрузки)
    uint8_t theme = HorizonStrings::kDefaultTheme; // 0..4 Matrix, 5..9 Hermes; цвет = theme % 5
    // Бренд прибора (пункт «Лого»): 0 - ПТК «Горизонт» (светлая сторона, блок
    // СНГ), 1 - CFT "Hermes" (тёмная сторона, блок НАТО). Меняет только
    // представление (титульный экран, название, подпись в меню) - протокол
    // и файлы общие, см. HorizonBrand.h.
    uint8_t brand = 0;
    // Язык интерфейса (пункт «Язык устройства»): 0 - русский, 1 - English.
    // Не связан с брендом: возможны любые комбинации.
    uint8_t lang = 0;
    // Ревизия платы 5"/7" по чипу STC8H1K28 (0x30). 0 - автоопределение
    // командой-эхом (см. HorizonStc::begin); 1 - V1.1 (0x05..0x10, зуммер
    // 0x15/0x16); 2 - V1.2+/V1.3+ (яркость 0..245, зуммер 246/247,
    // усилитель 248/249, тач 250); 3 - STC нет (V1.0: подсветка через
    // PCA9557, зуммер на GPIO8). Нужно потому, что после «холодного»
    // старта ревизия угадывается не всегда, а промах семейства даёт
    // «чёрный экран» (команда 0 = выключить подсветку) или «мёртвый тач».
    // На 3.5" (SPI) не используется.
    uint8_t stcFamily = 0;

    // --- Звук ---
    bool silent = false;   // бесшумный режим (без бипов уведомлений)
    uint8_t soundSet = 0;  // набор звуков 0..2 (см. HorizonSound)
    uint32_t dmsClearedAt = 0; // метка чистки личек: рестор старше отсекает (0 - не чистили)

    // --- Батарея (делитель 100к/100к на J15, замер в 1.7.0+) ---
    uint16_t vbatScale = 1000; // калибровка, промилле (800..1200)

    // --- Время (персист между перезагрузками, отдельный файл /horizon.time) ---
    uint32_t savedEpoch = 0; // последний известный epoch (UTC)
    uint32_t savedMs = 0;    // millis() в момент записи savedEpoch

    // --- Досье персонажа ---
    char charName[40] = ""; // позывной; пусто = kDefaultCallsign (см. HorizonStrings.h)
    char callsign[40] = "Новичок";
    uint8_t rank = 0;  // 0..3
    std::string characterRankId;
    std::string characterGroupId;
    uint8_t rankPermissions[HorizonStrings::kRankCount] = {};
    bool hasRankPermission(uint8_t rankIndex, uint8_t permission) const;
    uint8_t group = 0; // 0..9
    bool legacyHermesGroups = false; // старый конфиг хранит индексы каталога Hermes
    const char *builtinGroupLabel(uint8_t index) const;


    // --- Свой номер узла (персист: история восстанавливается до линка с радио) ---
    bool meshOwnerManaged = false; // explicit Horizon dossier provisioning
    uint32_t meshNode = 0; // 0 - радио ещё не представлялось

    // --- Точки карты (см. docs/MAP.md): счётчик живых ID <node>-<seq> ---
    uint16_t poiSeq = 0; // монотонный; после сброса занятые пропускает mapAllocId

    // --- Избранные контакты (номера узлов, персист в /horizon.cfg) ---
    static constexpr size_t kMaxFavorites = 16;
    std::vector<uint32_t> favorites;
    bool isFavorite(uint32_t node) const;
    void toggleFavorite(uint32_t node); // добавить/убрать (save отдельно!)

    HorizonConfig() = default;

    void load(void);
    bool loadFailed() const { return loadFailure; }
    bool save(void) const;
    bool saveFailed() const { return saveFailure; } // sticky this boot
    void loadTime(void);  // прочитать /horizon.time в savedEpoch/savedMs
    bool saveTime(uint32_t epoch, uint32_t ms) const; // записать /horizon.time
    void resetToDefaults(void);
    enum class ResetResult { PrepareFailed, CleanupFailed, CommitFailed, Ok };
    ResetResult resetAfterCleanup(const std::function<bool()> &cleanup);

    bool checkPin(const char *pin) const;      // мастер-PIN (досье, сброс)
    bool checkUnlockPin(const char *pin) const; // PIN пользователя ИЛИ мастер-PIN
    void setPin(const char *pin);
    void setUserPin(const char *pin);

    // Имя узла в mesh-сети, видимое другим игрокам: "Позывной [ТЕГ]"
    std::string meshLongName(const char *profileGroupTag = nullptr) const;
    // Короткое имя узла (до 4 байт UTF-8 без разрыва символа)
    std::string meshShortName(void) const;

    static HorizonConfig &instance(void);

  private:
    bool prepareSave(const char *temp) const;
    bool loadFailure = false;
    mutable bool saveFailure = false;
    HorizonConfig(const HorizonConfig &) = delete;
    HorizonConfig &operator=(const HorizonConfig &) = delete;
};

#endif // HORIZON_UI
