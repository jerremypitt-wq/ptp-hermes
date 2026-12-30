#pragma once
#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Горизонт» / CFT «Hermes» - строки интерфейса, звания, подразделения, темы.
// Всё в UTF-8. Лексика - милсим: звания и подразделения настраивает техник
// игры, поэтому списки вынесены сюда и правятся в одном месте.
// Шрифты: на 3.5" - ui_font_montserrat_* (кириллица + эмодзи 12/14),
// на планшете - ui_font_gm_* (кириллица + типографика, без эмодзи).

#ifdef HORIZON_UI

#include <stddef.h>
#include <stdint.h>

namespace HorizonStrings {

// Аппарат/версия
// Названия прибора здесь больше нет: их два и они переключаются пунктом
// «Лого» - ПТК «Горизонт» и CFT "Hermes" (см. HorizonBrand.h). Держать третью
// копию строки в строках интерфейса значило бы рано или поздно показать
// не то название на заставке.
// Версия прошивки: MAJOR.MINOR.PATCH. Бампить КАЖДЫМ функциональным
// изменением (MINOR - фича/партия, PATCH - хотфикс), чтобы по экрану «О приборе»,
// сплэшу и логу было видно, что зашито в устройство.
constexpr const char *kFirmwareVersion = "2.11.31";

// Звания (досье). Порядок = индекс в HorizonConfig::rank.
constexpr uint8_t kRankCount = 4;
extern const char *const kRanks[kRankCount];
// С этого звания разрешены объявления в общий канал и общие точки на карте.
constexpr uint8_t kRankOfficer = 2; // Офицер и Командир

// Подразделения/фракции (досье). Список задаёт техник игры - здесь только
// значения по умолчанию, дальше игрок выбирает из них в досье.
constexpr uint8_t kGroupCount = 10;
extern const char *const kGroups[kGroupCount];
// Короткие теги подразделений для сети (видны другим планшетам)
extern const char *const kHorizonGroups[kGroupCount];
extern const char *const kHorizonGroupTags[kGroupCount];
extern const char *const kGroupTags[kGroupCount];

// Типы точек карты (порядок = GmPoiType, docs/MAP.md §1.3).
// Милсим: КП, огневая точка, мина/растяжка, техника, наблюдательный пункт.
constexpr uint8_t kPoiTypeCount = 5;
extern const char *const kPoiTypes[kPoiTypeCount];

// Цветовые темы оформления
constexpr uint8_t kDefaultTheme = 4; // Зелёный; индексы прежних тем не сдвигаются

// Регионы LoRa (сокращённый список самых ходовых) + коды meshtastic
struct RegionEntry {
    const char *name;
    int code; // meshtastic_Config_LoRaConfig_RegionCode
};
extern const RegionEntry kRegions[];
extern const uint8_t kRegionCount;

// Модем-пресеты (сокращённый список)
struct PresetEntry {
    const char *name;
    int code; // meshtastic_Config_LoRaConfig_ModemPreset
};
extern const PresetEntry kPresets[];
extern const uint8_t kPresetCount;

// Роли устройства (сокращённый список)
struct RoleEntry {
    const char *name;
    int code; // meshtastic_Config_DeviceConfig_Role
};
extern const RoleEntry kRoles[];
extern const uint8_t kRoleCount;

// Таймауты экрана
struct TimeoutEntry {
    const char *name;
    int seconds; // 0 - никогда
};
extern const TimeoutEntry kTimeouts[];
extern const uint8_t kTimeoutCount;

// Простые ключи каналов (PSK shorthand): 0=без ключа, 1=default, 2..11=simple1..10
constexpr uint8_t kSimpleKeyCount = 12;
extern const char *const kSimpleKeys[kSimpleKeyCount];

// Глифы для плиток и значков.
// ВАЖНО: шрифты ui_font_montserrat_16/20 содержат только латиницу, Latin-1,
// греческий и кириллицу - БЕЗ символов и эмодзи. Шрифты 12/14 дополнительно
// содержат эмодзи U+1F300..U+1F6C6, но НЕ содержат Misc Symbols/Georgian/Dingbats
// (★ ⭐ ☢ ☰ ⚠ ⚙ ✉ отсутствуют ВО ВСЕХ размерах - проверено по cmap шрифтов).
// Поэтому: значки - только эмодзи из U+1F300..U+1F6C6 и только шрифтами 12/14.
//
// На планшете (5"/7") эмодзи не используются вообще: сгенерированные
// ui_font_gm_* намеренно без эмодзи, а все значки рисуются векторно
// (HorizonTheme::icon). Это даёт одинаково чёткий значок на 480x320 и 800x480
// и не зависит от того, попал ли нужный символ в шрифт.
constexpr const char *kGlyphGeneral = "📢"; // общий чат (мегафон)
constexpr const char *kGlyphGroup = "🌟";    // чат подразделения (звезда; ⭐ U+2B50 нет в шрифтах)
constexpr const char *kGlyphAnnounce = "📣"; // объявления (рупор)
constexpr const char *kGlyphContacts = "👥"; // контакты (люди)
constexpr const char *kGlyphChats = "💬";    // открытые чаты
constexpr const char *kGlyphDossier = "📋";  // досье
constexpr const char *kGlyphSettings = "🔧"; // настройки (ключ)
constexpr const char *kGlyphLock = "🔒";
constexpr const char *kGlyphUnlock = "🔓";
constexpr const char *kGlyphMaps = "🗺";  // карта
constexpr const char *kGlyphMail = "📩";  // непрочитанные/тосты
constexpr const char *kGlyphClock = "🕐"; // часы в статусбаре
constexpr const char *kGlyphWarn = "!";   // ASCII: misc-символов нет в шрифтах
constexpr const char *kGlyphTrash = "🗑"; // корзина (есть в montserrat-12/14)

// Значки статусбара. На планшете эмодзи-шрифта нет, поэтому там вместо глифа
// рисуется векторная иконка (HorizonTheme::icon), а строки ниже - запасной
// вариант для 3.5" и для текстовых логов.
constexpr const char *kGlyphBattFull = "🔋";
constexpr const char *kGlyphBattLow = "🪫";
constexpr const char *kGlyphRadio = "📡";
constexpr const char *kGlyphBeacon = "📍";

// Скопировать строку в буфер cap байт, не разрывая UTF-8 символ на границе.
// Строки, влезшие целиком, не трогает вообще; режет хвост только при переполнении.
void copyUtf8(char *dst, size_t cap, const char *src);



} // namespace HorizonStrings

// Векторные значки (HorizonTheme::icon). namespace НЕ вложен в HorizonStrings:
// значок - свойство интерфейса, а не строк, и вложенность только мешала бы
// объявлениям в HorizonTheme.h. Порядок = порядок плиток меню (первые восемь
// совпадают с плитками 1:1), остальные - служебные.
namespace HorizonIcon {
enum Id : uint8_t {
    GeneralChat = 0, // мегафон: общий канал
    SquadChat,       // звезда: чат подразделения
    Announce,        // рупор: объявления
    Contacts,        // две фигуры
    Chats,           // два облачка
    Dossier,         // планшет-документ
    Wallet,          // кошелёк / монета
    Settings,        // шестерня
    Maps,            // карта (складка)
    Battery,         // батарея
    Radio,           // антенна/эфир
    Beacons,         // маяк
    Warning,         // треугольник
    Lock,            // замок
    Trash,           // корзина
    Clock,           // часы
    Edit,            // карандаш; не зависит от наличия emoji в шрифте
    Home,            // возврат в главное меню
    FavoriteOutline,
    FavoriteFilled,
    Refresh,
    Count
};
} // namespace HorizonIcon

#endif // HORIZON_UI
