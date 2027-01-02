#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Горизонт» - загрузка/сохранение настроек.
#ifdef HORIZON_UI

#include "horizon/HzWalletDecimal.h"
#include "horizon/HorizonBrand.h"
#include "horizon/HorizonConfig.h"
#include "horizon/HorizonActivity.h"
#include "horizon/HorizonCheckedTextFile.h"
#include "horizon/HorizonFileParsing.h"
#include "horizon/HorizonLang.h"
#include "horizon/HorizonSecurity.h"
#include "horizon/HorizonStrings.h"
#include "horizon/HzDossierIdentity.h"
#include "util/ILog.h"
#include <errno.h>
#if defined(ESP32) && !defined(ARCH_PORTDUINO)
#include <sys/stat.h>
#endif
#include <stdio.h>
#include <stdlib.h> // strtol
#include <string.h>

#if defined(ARCH_PORTDUINO)
#include "PortduinoFS.h"
static fs::FS &cfgFs = PortduinoFS;
#else
#include "LittleFS.h"
static fs::FS &cfgFs = LittleFS;
#endif

namespace {
constexpr const char *kPath = "/horizon.cfg";
constexpr const char *kTimePath = "/horizon.time";

void copyField(char *dst, size_t cap, const char *src)
{
    if (!src || !*src)
        return; // пустое значение - оставляем текущее
    HorizonStrings::copyUtf8(dst, cap, src);
    // убрать \r \n на конце
    size_t n = strlen(dst);
    while (n > 0 && (dst[n - 1] == '\r' || dst[n - 1] == '\n'))
        dst[--n] = '\0';
}

int parseInt(const char *s, int fallback, int lo, int hi)
{
    if (!s || !*s)
        return fallback;
    char *end = nullptr;
    errno = 0;
    long value = strtol(s, &end, 10);
    if (end == s || *end)
        return fallback;
    if (errno == ERANGE)
        return value < 0 ? lo : hi;
    if (value < lo)
        return lo;
    if (value > hi)
        return hi;
    return static_cast<int>(value);
}

// Узлы сохраняются в hex. Запрещаем знак, хвост и переполнение: они не
// должны превращаться в другой node ID при приведении к uint32_t.
bool parseNode(const char *first, const char *last, uint32_t &node)
{
    while (first < last && (*first == ' ' || *first == '\t'))
        ++first;
    while (first < last && (last[-1] == ' ' || last[-1] == '\t'))
        --last;
    if (last - first >= 2 && first[0] == '0' && (first[1] == 'x' || first[1] == 'X'))
        first += 2;
    return HorizonFileParsing::parseUnsigned(first, last, 16, node);
}

// Обрезать UTF-8 строку до maxBytes байт, не разрывая символ.
std::string utf8Truncate(const std::string &s, size_t maxBytes)
{
    if (s.size() <= maxBytes)
        return s;
    size_t n = maxBytes;
    while (n > 0 && (s[n] & 0xC0) == 0x80)
        n--;
    return s.substr(0, n);
}
} // namespace

HorizonConfig &HorizonConfig::instance(void)
{
    static HorizonConfig cfg;
    return cfg;
}

void HorizonConfig::resetToDefaults(void)
{
    walletProfileOperation[0] = '\0';
    walletProfileBalance = 0;
    walletProfileOwner = 0;
    walletProfilePending = false;
    profileSlot = 0xff;
    profileTheme = 0;
    profileCrc = 0;
    walletEnabled = false;
    walletAcceptPayments = true;
    walletNotifications = true;
    strcpy(walletCurrency, "КР");
    currencyForms = {};
    generalCh = 0;
    groupCh = 1;
    announceCh = 2;
    strcpy(masterPin, "0000");
    userPin[0] = '\0';
    lockEnabled = false;
    lockTimeoutSec = 300;
    brightness = 180;
    timeoutSec = 60;
    orientation = kDefaultOrientation;
    stcFamily = 0;
    theme = HorizonStrings::kDefaultTheme;
    brand = 0;
    lang = 0;
    silent = false;
    soundSet = 0;
    vbatScale = 1000;
    dmsClearedAt = 0;
    strcpy(charName, ""); // пусто = подставится kDefaultCallsign
    strcpy(callsign, "Новичок");
    rank = 0;
    group = 0;
    characterRankId.clear();
    characterGroupId.clear();
    legacyHermesGroups = false;
    for (uint8_t i = 0; i < HorizonStrings::kRankCount; ++i)
        rankPermissions[i] = 0;
    if (HorizonStrings::kRankCount > 2)
        rankPermissions[2] = kPermAnnouncements | kPermPoiCreateGlobal;
    if (HorizonStrings::kRankCount > 3)
        rankPermissions[3] = kKnownRankPermissions;
    meshOwnerManaged = false;
    meshNode = 0;
    poiSeq = 0;
    favorites.clear();
}

bool HorizonConfig::hasRankPermission(uint8_t rankIndex, uint8_t permission) const
{
    return rankIndex < HorizonStrings::kRankCount && permission != 0 &&
           (rankPermissions[rankIndex] & permission) == permission;
}

bool HorizonConfig::isFavorite(uint32_t node) const
{
    if (!node)
        return false;
    for (uint32_t f : favorites) {
        if (f == node)
            return true;
    }
    return false;
}

void HorizonConfig::toggleFavorite(uint32_t node)
{
    if (!node)
        return;
    for (auto it = favorites.begin(); it != favorites.end(); ++it) {
        if (*it == node) {
            favorites.erase(it);
            return;
        }
    }
    while (favorites.size() >= kMaxFavorites)
        favorites.erase(favorites.begin()); // переполнено - вытеснить старейшее
    favorites.push_back(node);
}

bool HorizonConfig::validWalletCurrency(const char *label)
{
    size_t count = 0;
    bool visible = false;
    const auto *p = reinterpret_cast<const uint8_t *>(label);
    while (*p) {
        const uint8_t lead = *p++;
        unsigned extra = 0;
        uint32_t cp = lead;
        if (lead >= 0xc2 && lead <= 0xdf) { extra = 1; cp &= 0x1f; }
        else if (lead >= 0xe0 && lead <= 0xef) { extra = 2; cp &= 0x0f; }
        else if (lead >= 0xf0 && lead <= 0xf4) { extra = 3; cp &= 0x07; }
        else if (lead >= 0x80) return false;
        for (unsigned i = 0; i < extra; ++i) {
            if ((*p & 0xc0) != 0x80) return false;
            cp = (cp << 6) | (*p++ & 0x3f);
        }
        if ((extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000) ||
            cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff) ||
            cp < 0x20 || (cp >= 0x7f && cp <= 0x9f) || ++count > 16)
            return false;
        visible |= cp != 0x20;
    }
    return visible;
}

bool HorizonConfig::parseCurrency(const char *wire, char (&one)[kWalletCurrencyBytes], CurrencyForms &forms)
{
    // Prefix longer than the legacy 16-character limit. Old firmware
    // rejects this optional extension before installing a profile.
    constexpr char prefix[] = "HORIZON_FORMS_V1|";
    if (!wire) return false;
    if (strncmp(wire, prefix, sizeof(prefix)-1)) {
        if (!validWalletCurrency(wire)) return false;
        strcpy(one, wire);
        forms = {};
        return true;
    }
    const char *begin = wire + sizeof(prefix)-1;
    const char *first = strchr(begin, '|');
    const char *second = first ? strchr(first+1, '|') : nullptr;
    if (!second || strchr(second+1, '|')) return false;
    const auto copy = [](char *dst, const char *start, const char *end) {
        const size_t n = end-start;
        if (n >= kWalletCurrencyBytes) return false;
        memcpy(dst,start,n);
        dst[n]=0;
        return validWalletCurrency(dst);
    };
    return copy(one,begin,first) && copy(forms.few,first+1,second) &&
           copy(forms.many,second+1,second+1+strlen(second+1));
}

const char *HorizonConfig::currencyFor(uint64_t amount) const
{
    const unsigned last = amount % 10, pair = amount % 100;
    if (last == 1 && pair != 11) return walletCurrency;
    const bool few = last >= 2 && last <= 4 && (pair < 12 || pair > 14);
    if (currencyForms.few[0] && currencyForms.many[0])
        return few ? currencyForms.few : currencyForms.many;
    // Keep abbreviations and arbitrary game vocabulary intact.
    static const struct { const char *one, *few, *many; } names[] = {
        {"рубль","рубля","рублей"}, {"Рубль","Рубля","Рублей"},
        {"жетон","жетона","жетонов"}, {"Жетон","Жетона","Жетонов"},
        {"монета","монеты","монет"}, {"Монета","Монеты","Монет"},
        {"кредит","кредита","кредитов"}, {"Кредит","Кредита","Кредитов"},
        {"балл","балла","баллов"}, {"Балл","Балла","Баллов"},
        {"очко","очка","очков"}, {"Очко","Очка","Очков"}
    };
    for (const auto &name : names)
        if (!strcmp(walletCurrency, name.one)) return few ? name.few : name.many;
    return walletCurrency;
}

namespace {
// CRC-32/ISO-HDLC detects accidental corruption, not intentional modification.
std::string configHeader(const std::string &body)
{
    uint32_t crc = 0xffffffffu;
    for (unsigned char byte : body) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
    }
    char header[32];
    snprintf(header, sizeof(header), "hzConfig1=%08lx\n", (unsigned long)~crc);
    return header;
}

struct ConfigSnapshot {
    std::string bytes;
    size_t pos = 0;
    bool available() const { return pos < bytes.size(); }
    int read() { return available() ? (unsigned char)bytes[pos++] : -1; }
};

bool missingConfig()
{
#if defined(ESP32) && !defined(ARCH_PORTDUINO)
    // Arduino LittleFS.begin(false) uses /littlefs. Distinguish ENOENT
    // from a missing mount or an unreadable file before using defaults.
    struct stat info{};
    if (!LittleFS.totalBytes()) return false;
    return stat("/littlefs/horizon.cfg", &info) != 0 && errno == ENOENT;
#else
    return !cfgFs.exists(kPath);
#endif
}
}

void HorizonConfig::load(void)
{
    resetToDefaults();
    loadFailure = false;
    auto reject = [this]() {
        resetToDefaults();
        loadFailure = true;
        lockEnabled = true;
        masterPin[0] = userPin[0] = 0;
        ILOG_ERROR("Horizon: config unreadable, restore verified backup");
    };
    File source = cfgFs.open(kPath, "r");
    if (!source) {
        if (!missingConfig() || cfgFs.exists("/horizon.cfg.tmp")) reject();
        return;
    }
    ConfigSnapshot f;
    const size_t size = source.size();
    if (!size || size > 4096) return reject();
    f.bytes.resize(size);
    if (source.read(reinterpret_cast<uint8_t *>(&f.bytes[0]), size) != size ||
        source.size() != size || f.bytes.find('=') == std::string::npos) return reject();
    source.close();
    const bool versioned = f.bytes.compare(0, 8, "hzConfig") == 0;
    if (versioned) {
        const size_t first = f.bytes.find('\n');
        if (first != 18 || f.bytes.substr(0, first+1) != configHeader(f.bytes.substr(first+1)))
            return reject();
        f.pos = first+1;
    } else if (f.bytes.find("\nhzEnd=") != std::string::npos) {
        return reject();
    }
    bool masterSeen = false, userSeen = false, lockSeen = false, endSeen = false;
    bool currentLayout = versioned;
    bool favoritesSeen = false;
    // Старые файлы сохраняли только числовой индекс подразделения Hermes.
    // Явная запись каталога появляется при следующем обычном сохранении.
    legacyHermesGroups = true;
    char line[160]; // строка FAV с 16 узлами - самая длинная
    while (f.available()) {
        // Не применять префикс повреждённой строки и не трактовать её хвост
        // как отдельный ключ (например, silent=0 или lockEnabled=0).
        const size_t lineStart = f.pos;
        if (!HorizonFileParsing::readLine(f, line)) {
            if (versioned || f.bytes.compare(lineStart, 10, "masterPin=") == 0 ||
                f.bytes.compare(lineStart, 8, "userPin=") == 0 ||
                (!lockSeen && f.bytes.compare(lineStart, 12, "lockEnabled=") == 0)) return reject();
            continue;
        }
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        const char *key = line;
        const char *val = eq + 1;
        if (!strcmp(key, "hzEnd")) {
            if (!versioned || strcmp(val, "1") || f.available()) return reject();
            endSeen = true;
        }
        if (!strcmp(key, "favorites")) favoritesSeen = true;
        if (!strcmp(key, "walletEnabled")) currentLayout = true;
        if (!strcmp(key, "walletEnabled"))
            walletEnabled = parseInt(val, 0, 0, 1) != 0;
        else if (!strcmp(key, "profileTheme"))
            profileTheme = (uint8_t)parseInt(val, 0, 0, 63);
        else if (!strcmp(key, "portableProfile")) {
            unsigned slot = 0;
            unsigned long crc = 0;
            char extra;
            if (sscanf(val, "%u,%lx%c", &slot, &crc, &extra) == 2 && slot < 2 && crc <= UINT32_MAX) {
                profileSlot = static_cast<uint8_t>(slot);
                profileCrc = static_cast<uint32_t>(crc);
            }
        }
        else if (!strcmp(key, "walletProfilePending")) {
            uint64_t balance = 0;
            char amount[21] = {};
            unsigned long owner = 0;
            char token[33] = {};
            char extra;
            if (sscanf(val, "%32[0-9a-f],%lx,%20[0-9]%c", token, &owner, amount, &extra) == 3 &&
                strlen(token) == 32 && owner && owner <= UINT32_MAX &&
                HzWallet::parseDecimal(amount, balance) && balance <= INT64_MAX) {
                strcpy(walletProfileOperation, token);
                walletProfileBalance = balance;
                walletProfileOwner = static_cast<uint32_t>(owner);
                walletProfilePending = true;
            }
        }
        else if (!strcmp(key, "walletAcceptPayments"))
            walletAcceptPayments = parseInt(val, 1, 0, 1) != 0;
        else if (!strcmp(key, "walletNotifications"))
            walletNotifications = parseInt(val, 1, 0, 1) != 0;
        else if (!strcmp(key, "walletCurrency")) {
            if (validWalletCurrency(val))
                strcpy(walletCurrency, val);
        } else if (!strcmp(key, "walletFew")) {
            if (validWalletCurrency(val)) strcpy(currencyForms.few, val);
        } else if (!strcmp(key, "walletMany")) {
            if (validWalletCurrency(val)) strcpy(currencyForms.many, val);
        } else if (!strcmp(key, "generalCh"))
            generalCh = (uint8_t)parseInt(val, 0, 0, 7);
        else if (!strcmp(key, "groupCh"))
            groupCh = (uint8_t)parseInt(val, 1, 0, 7);
        else if (!strcmp(key, "announceCh"))
            announceCh = (uint8_t)parseInt(val, 2, 0, 7);
        else if (!strcmp(key, "masterPin")) {
            // Сохранённые PIN длиной 5-8 остаются рабочими до смены на
            // новый 4-значный: иначе обновление прошивки отрезало бы
            // владельца от Мастера. Принимаем только цифры и только 4..8.
            if (masterSeen || !HorizonSecurity::validPinDigits(val, 8)) return reject();
            masterSeen = true;
            copyField(masterPin, sizeof(masterPin), val);
        }
        else if (!strcmp(key, "userPin")) {
            if (userSeen || (*val && !HorizonSecurity::validFourDigitPin(val))) return reject();
            userSeen = true;
            if (*val) memcpy(userPin, val, 5);
        } else if (!strcmp(key, "lockEnabled")) {
            if (lockSeen || (strcmp(val, "0") && strcmp(val, "1"))) return reject();
            lockSeen = true;
            lockEnabled = *val == '1';
        }
        else if (!strcmp(key, "lockTimeoutSec"))
            lockTimeoutSec = HorizonSecurity::normalizeLockTimeout(parseInt(val, 300, 60, 1800));
        else if (!strcmp(key, "brightness"))
            brightness = (uint8_t)parseInt(val, 180, 20, 255);
        else if (!strcmp(key, "timeoutSec"))
            timeoutSec = (uint16_t)parseInt(val, 60, 0, 3600);
        else if (!strcmp(key, "orientation"))
            orientation = (uint8_t)parseInt(val, kDefaultOrientation, 0, 1);
        else if (!strcmp(key, "stcFamily"))
            stcFamily = (uint8_t)parseInt(val, 0, 0, 3);
        else if (!strcmp(key, "theme")) {
            // 0..3 сохранены; 4 — Matrix. Старый индекс 5 -> цветовой вариант 3.
            int savedTheme = parseInt(val, HorizonStrings::kDefaultTheme, 0, 5);
            theme = (uint8_t)(savedTheme == 5 ? 3 : savedTheme);
        }
        else if (!strcmp(key, "appearance"))
            theme = (uint8_t)parseInt(val, HorizonStrings::kDefaultTheme, 0, 9);
        // Бренд и язык: ключи brand/lang. Старые конфиги их не знают -
        // тогда остаются значения по умолчанию (ПТК «Горизонт», русский).
        else if (!strcmp(key, "brand"))
            brand = (uint8_t)parseInt(val, 0, 0, (int)HorizonBrand::Id::COUNT - 1);
        else if (!strcmp(key, "lang"))
            lang = (uint8_t)parseInt(val, 0, 0, (int)HorizonLang::Lang::COUNT - 1);
        else if (!strcmp(key, "silent"))
            silent = parseInt(val, 0, 0, 1) != 0;
        else if (!strcmp(key, "soundSet"))
            soundSet = (uint8_t)parseInt(val, 0, 0, 2);
        else if (!strcmp(key, "vbatScale"))
            vbatScale = (uint16_t)parseInt(val, 1000, 800, 1200);
        else if (!strcmp(key, "dmsClearedAt"))
            dmsClearedAt = (uint32_t)parseInt(val, 0, 0, 2147483647);
        else if (!strcmp(key, "charName"))
            copyField(charName, sizeof(charName), val);
        else if (!strcmp(key, "callsign"))
            copyField(callsign, sizeof(callsign), val);
        else if (!strcmp(key, "rank"))
            rank = (uint8_t)parseInt(val, 0, 0, (int)HorizonStrings::kRankCount - 1);
        else if (!strcmp(key, "characterRankId") && HzDossierIdentity::validKey(val, strlen(val)))
            characterRankId = val;
        else if (!strcmp(key, "characterGroupId") && HzDossierIdentity::validKey(val, strlen(val)))
            characterGroupId = val;
        else if (!strncmp(key, "rankPerm", 8) && key[8] >= '0' &&
                 key[8] < ('0' + HorizonStrings::kRankCount) && key[9] == '\0') {
            const uint8_t index = (uint8_t)(key[8] - '0');
            rankPermissions[index] = (uint8_t)parseInt(
                val, rankPermissions[index], 0, kKnownRankPermissions);
        }
        else if (!strcmp(key, "builtinDossier")) {
            if (!strcmp(val, "horizon")) legacyHermesGroups = false;
            else if (!strcmp(val, "hermes")) legacyHermesGroups = true;
        }
        else if (!strcmp(key, "group"))
            group = (uint8_t)parseInt(val, 0, 0, (int)HorizonStrings::kGroupCount - 1);
        else if (!strcmp(key, "meshOwnerManaged"))
            meshOwnerManaged = parseInt(val, 0, 0, 1) != 0;
        else if (!strcmp(key, "meshNode")) {
            uint32_t node = 0;
            meshNode = parseNode(val, val + strlen(val), node) ? node : 0;
        }
        else if (!strcmp(key, "poiSeq"))
            poiSeq = (uint16_t)parseInt(val, 0, 0, 65535);
        else if (!strcmp(key, "favorites")) {
            favorites.clear();
            // Список hex через запятую; плохой элемент пропускаем целиком,
            // остальные не теряем и никогда не принимаем обрезанный ID.
            const char *p = val;
            while (*p && favorites.size() < kMaxFavorites) {
                const char *end = strchr(p, ',');
                if (!end)
                    end = p + strlen(p);
                uint32_t node = 0;
                if (parseNode(p, end, node) && node)
                    favorites.push_back(node);
                p = *end ? end + 1 : end;
            }
        }
    }
    if ((versioned && !endSeen) ||
        (currentLayout && (!favoritesSeen || !masterSeen || !userSeen || !lockSeen || f.bytes.back() != '\n')) ||
        (lockEnabled && (!masterSeen || !userPin[0])) ||
        (userPin[0] && (!masterSeen || !lockSeen))) return reject();
    ILOG_INFO("Horizon: config loaded (ch %u/%u/%u, theme %u, orient %u)", generalCh, groupCh, announceCh, theme,
              orientation);
}

bool HorizonConfig::prepareSave(const char *temp) const
{
    if (loadFailure) { saveFailure = true; return false; }
    // Names are values in a line-based format, not new configuration lines.
    if (!HorizonSecurity::validPinDigits(masterPin, 8) ||
        ((lockEnabled || *userPin) && !HorizonSecurity::validFourDigitPin(userPin)) ||
        strpbrk(charName, "\r\n") || strpbrk(callsign, "\r\n")) {
        saveFailure = true;
        return false;
    }
    HorizonCheckedTextFile::Builder f;
    f.printf("walletEnabled=%u\n", walletEnabled ? 1 : 0);
    if (profileSlot < 2) {
        f.printf("portableProfile=%u,%08lx\n", profileSlot, static_cast<unsigned long>(profileCrc));
        f.printf("profileTheme=%u\n", profileTheme);
    }
    if (walletProfilePending) {
        char amount[21];
        f.printf("walletProfilePending=%s,%lx,%s\n", walletProfileOperation,
                 static_cast<unsigned long>(walletProfileOwner),
                 HzWallet::decimalText(walletProfileBalance, amount));
    }
    f.printf("walletCurrency=%s\n", walletCurrency);
    if (currencyForms.few[0] && currencyForms.many[0]) {
        f.printf("walletFew=%s\n", currencyForms.few);
        f.printf("walletMany=%s\n", currencyForms.many);
    }
    f.printf("walletAcceptPayments=%u\n", walletAcceptPayments ? 1 : 0);
    f.printf("walletNotifications=%u\n", walletNotifications ? 1 : 0);
    f.printf("generalCh=%u\n", generalCh);
    f.printf("groupCh=%u\n", groupCh);
    f.printf("announceCh=%u\n", announceCh);
    f.printf("masterPin=%s\n", masterPin);
    f.printf("userPin=%s\n", userPin);
    f.printf("lockEnabled=%u\n", lockEnabled ? 1 : 0);
    f.printf("lockTimeoutSec=%u\n", lockTimeoutSec);
    f.printf("brightness=%u\n", brightness);
    f.printf("timeoutSec=%u\n", timeoutSec);
    f.printf("orientation=%u\n", orientation);
    f.printf("theme=%u\n", theme % 5); // compatibility with older firmware
    f.printf("appearance=%u\n", theme);
    f.printf("brand=%u\n", brand);
    f.printf("lang=%u\n", lang);
    f.printf("stcFamily=%u\n", stcFamily);
    f.printf("silent=%u\n", silent ? 1 : 0);
    f.printf("soundSet=%u\n", soundSet);
    f.printf("vbatScale=%u\n", vbatScale);
    f.printf("dmsClearedAt=%u\n", (unsigned)dmsClearedAt);
    f.printf("charName=%s\n", charName);
    f.printf("callsign=%s\n", callsign);
    // Keep an older reader from clamping a custom rank up to its highest
    // legacy tier. Current readers recover the full choice from the key.
    f.printf("rank=%u\n", rank < HorizonStrings::kRankCount ? rank : 0);
    if (!characterRankId.empty()) f.printf("characterRankId=%s\n", characterRankId.c_str());
    if (!characterGroupId.empty()) f.printf("characterGroupId=%s\n", characterGroupId.c_str());
    for (uint8_t i = 0; i < HorizonStrings::kRankCount; ++i)
        f.printf("rankPerm%u=%u\n", (unsigned)i,
                 (unsigned)(rankPermissions[i] & kKnownRankPermissions));
    f.printf("builtinDossier=%s\n", legacyHermesGroups ? "hermes" : "horizon");
    f.printf("group=%u\n", group < HorizonStrings::kGroupCount ? group : 0);
    f.printf("meshOwnerManaged=%u\n", meshOwnerManaged ? 1 : 0);
    f.printf("meshNode=%08x\n", (unsigned)meshNode);
    f.printf("poiSeq=%u\n", poiSeq);
    f.printf("favorites=");
    for (size_t i = 0; i < favorites.size(); i++)
        f.printf(i ? ",%08x" : "%08x", (unsigned)favorites[i]);
    f.printf("\n");
    f.printf("hzEnd=1\n");
    if (!f.ok() || !HorizonCheckedTextFile::prepare(cfgFs, temp, configHeader(f.text()) + f.text())) {
        saveFailure = true;
        ILOG_ERROR("Horizon: config save failed; original retained");
        return false;
    }
    return true;
}

bool HorizonConfig::save(void) const
{
    constexpr auto tmp = "/horizon.cfg.tmp";
    if (!prepareSave(tmp) || !cfgFs.rename(tmp, kPath)) {
        saveFailure = true;
        return false;
    }
    ILOG_INFO("Horizon: config saved");
    return true;
}

HorizonConfig::ResetResult HorizonConfig::resetAfterCleanup(const std::function<bool()> &cleanup)
{
    // Never install default PINs while retained data may still be accessible.
    // Boot reads only kPath. An interrupted attempt is never resumed implicitly.
    constexpr auto tmp = "/horizon.reset.tmp";
    if (loadFailure || walletProfilePending || !cleanup) return ResetResult::PrepareFailed;
    HorizonConfig defaults;
    defaults.resetToDefaults();
    if (!defaults.prepareSave(tmp)) {
        saveFailure = true;
        return ResetResult::PrepareFailed;
    }
    if (!cleanup()) return ResetResult::CleanupFailed;
    if (!cfgFs.rename(tmp, kPath)) {
        saveFailure = true;
        return ResetResult::CommitFailed;
    }
    resetToDefaults();
    return ResetResult::Ok;
}

void HorizonConfig::loadTime(void)
{
    savedEpoch = 0;
    savedMs = 0;
    File f = cfgFs.open(kTimePath, "r");
    if (!f)
        return;
    char line[48];
    bool valid = HorizonFileParsing::readLine(f, line);
    f.close();
    if (!valid)
        return;
    char *sep = line;
    while (*sep && *sep != ' ' && *sep != '\t')
        ++sep;
    if (!*sep)
        return;
    *sep++ = '\0';
    while (*sep == ' ' || *sep == '\t')
        ++sep;
    char *end = sep + strlen(sep);
    while (end > sep && (end[-1] == ' ' || end[-1] == '\t'))
        --end;
    uint32_t epoch = 0, ms = 0;
    if (HorizonFileParsing::parseUnsigned(line, line + strlen(line), 10, epoch) && epoch > 1000000 &&
        HorizonFileParsing::parseUnsigned(sep, end, 10, ms)) {
        savedEpoch = epoch;
        savedMs = ms;
    }
}

bool HorizonConfig::saveTime(uint32_t epoch, uint32_t ms) const
{
    if (epoch < 1000000) return false;
    HorizonCheckedTextFile::Builder f;
    f.printf("%lu %lu\n", (unsigned long)epoch, (unsigned long)ms);
    if (!f.ok() || !HorizonCheckedTextFile::replace(cfgFs, kTimePath, "/horizon.time.tmp", f.text())) {
        saveFailure = true;
        ILOG_ERROR("Horizon: time save failed; original retained");
        return false;
    }
    ++horizonActivity().clockWrites;
    return true;
}

bool HorizonConfig::checkPin(const char *pin) const
{
    return !loadFailure && HorizonSecurity::matchesPin(pin, masterPin, 8);
}

bool HorizonConfig::checkUnlockPin(const char *pin) const
{
    return !loadFailure && HorizonSecurity::authorizeUser(pin, userPin, masterPin);
}

void HorizonConfig::setUserPin(const char *pin)
{
    if (HorizonSecurity::validFourDigitPin(pin))
        memcpy(userPin, pin, 5);
}

void HorizonConfig::setPin(const char *pin)
{
    // Новый мастер-PIN - ровно 4 цифры. Пустое/битое значение не превращаем
    // в «0000» молча: сброс на заводской PIN - это потеря защиты, а не смена.
    if (HorizonSecurity::validFourDigitPin(pin))
        memcpy(masterPin, pin, 5);
}

const char *HorizonConfig::builtinGroupLabel(uint8_t index) const
{
    const auto &labels = legacyHermesGroups ? HorizonStrings::kGroups : HorizonStrings::kHorizonGroups;
    return labels[index < HorizonStrings::kGroupCount ? index : 0];
}

std::string HorizonConfig::meshLongName(const char *profileGroupTag) const
{
    // Формат: "Позывной [ТЕГ]", лимит - 24 байта UTF-8 (прошивка обрежет лишнее).
    const auto &tags = legacyHermesGroups ? HorizonStrings::kGroupTags : HorizonStrings::kHorizonGroupTags;
    const char *selected = profileGroupTag ? profileGroupTag : tags[group < HorizonStrings::kGroupCount ? group : 0];
    std::string tag = *selected ? std::string(" [") + selected + "]" : "";
    std::string cs = callsign;
    // Оставляем место под пробел и тег
    size_t room = 24 > tag.size() ? 24 - tag.size() : 8;
    cs = utf8Truncate(cs, room);
    if (cs.empty())
        cs = "Боец"; // пустое досье: не отправляем в эфир пустую строку
    return cs + tag;
}

std::string HorizonConfig::meshShortName(void) const
{
    std::string cs = callsign;
    std::string s = utf8Truncate(cs, 4);
    if (s.empty())
        s = "TRM"; // короткое имя Meshtastic: 4 байта, латиница безопаснее
    return s;
}

#endif // HORIZON_UI
