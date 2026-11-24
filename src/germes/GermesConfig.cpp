#include "germes_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Гермес» - загрузка/сохранение настроек.
#ifdef GERMES_UI

#include "germes/GermesBrand.h"
#include "germes/GermesConfig.h"
#include "germes/GermesLang.h"
#include "germes/GermesSecurity.h"
#include "germes/GermesStrings.h"
#include "util/ILog.h"
#include <stdio.h>
#include <stdlib.h> // atoi
#include <string.h>

#if defined(ARCH_PORTDUINO)
#include "PortduinoFS.h"
static fs::FS &cfgFs = PortduinoFS;
#else
#include "LittleFS.h"
static fs::FS &cfgFs = LittleFS;
#endif

namespace {
constexpr const char *kPath = "/germes.cfg";
constexpr const char *kTimePath = "/germes.time";

void copyField(char *dst, size_t cap, const char *src)
{
    if (!src || !*src)
        return; // пустое значение - оставляем текущее
    GermesStrings::copyUtf8(dst, cap, src);
    // убрать \r \n на конце
    size_t n = strlen(dst);
    while (n > 0 && (dst[n - 1] == '\r' || dst[n - 1] == '\n'))
        dst[--n] = '\0';
}

int parseInt(const char *s, int fallback, int lo, int hi)
{
    if (!s || !*s)
        return fallback;
    int v = atoi(s);
    if (v < lo)
        v = lo;
    if (v > hi)
        v = hi;
    return v;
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

GermesConfig &GermesConfig::instance(void)
{
    static GermesConfig cfg;
    return cfg;
}

void GermesConfig::resetToDefaults(void)
{
    generalCh = 0;
    groupCh = 1;
    announceCh = 2;
    strcpy(masterPin, "0000");
    userPin[0] = '\0';
    lockEnabled = false;
    lockTimeoutSec = 300;
    brightness = 180;
    timeoutSec = 60;
    orientation = 0;
    theme = 0;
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
    meshNode = 0;
    poiSeq = 0;
    favorites.clear();
}

bool GermesConfig::isFavorite(uint32_t node) const
{
    if (!node)
        return false;
    for (uint32_t f : favorites) {
        if (f == node)
            return true;
    }
    return false;
}

void GermesConfig::toggleFavorite(uint32_t node)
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

void GermesConfig::load(void)
{
    resetToDefaults();
    File f = cfgFs.open(kPath, "r");
    if (!f) {
        ILOG_INFO("Germes: no config file, using defaults");
        return;
    }
    char line[160]; // строка FAV с 16 узлами - самая длинная
    while (f.available()) {
        size_t n = f.readBytesUntil('\n', line, sizeof(line) - 1);
        line[n] = '\0';
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        const char *key = line;
        const char *val = eq + 1;
        if (!strcmp(key, "generalCh"))
            generalCh = (uint8_t)parseInt(val, 0, 0, 7);
        else if (!strcmp(key, "groupCh"))
            groupCh = (uint8_t)parseInt(val, 1, 0, 7);
        else if (!strcmp(key, "announceCh"))
            announceCh = (uint8_t)parseInt(val, 2, 0, 7);
        else if (!strcmp(key, "masterPin")) {
            // Сохранённые PIN длиной 5-8 остаются рабочими до смены на
            // новый 4-значный: иначе обновление прошивки отрезало бы
            // владельца от Мастера. Принимаем только цифры и только 4..8.
            size_t len = strlen(val);
            bool digits = len >= 4 && len <= 8;
            for (const char *c = val; digits && *c; ++c)
                digits = *c >= '0' && *c <= '9';
            if (digits)
                copyField(masterPin, sizeof(masterPin), val);
        }
        // PIN пользователя - только 4 цифры. Испорченную строку в файле
        // молча пропускаем: запор останется выключенным, прибор не залипнет.
        else if (!strcmp(key, "userPin")) {
            if (GermesSecurity::validFourDigitPin(val))
                memcpy(userPin, val, 5);
        }
        else if (!strcmp(key, "lockEnabled"))
            lockEnabled = parseInt(val, 0, 0, 1) != 0;
        else if (!strcmp(key, "lockTimeoutSec"))
            lockTimeoutSec = GermesSecurity::normalizeLockTimeout(parseInt(val, 300, 60, 1800));
        else if (!strcmp(key, "brightness"))
            brightness = (uint8_t)parseInt(val, 180, 20, 255);
        else if (!strcmp(key, "timeoutSec"))
            timeoutSec = (uint16_t)parseInt(val, 60, 0, 3600);
        else if (!strcmp(key, "orientation"))
            orientation = (uint8_t)parseInt(val, 0, 0, 1);
        else if (!strcmp(key, "stcFamily"))
            stcFamily = (uint8_t)parseInt(val, 0, 0, 3);
        else if (!strcmp(key, "theme"))
            theme = (uint8_t)parseInt(val, 0, 0, (int)GermesStrings::kThemeCount - 1);
        // Бренд и язык: ключи brand/lang. Старые конфиги их не знают -
        // тогда остаются значения по умолчанию (ПТК «Гермес», русский).
        else if (!strcmp(key, "brand"))
            brand = (uint8_t)parseInt(val, 0, 0, (int)GermesBrand::Id::COUNT - 1);
        else if (!strcmp(key, "lang"))
            lang = (uint8_t)parseInt(val, 0, 0, (int)GermesLang::Lang::COUNT - 1);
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
            rank = (uint8_t)parseInt(val, 0, 0, (int)GermesStrings::kRankCount - 1);
        else if (!strcmp(key, "group"))
            group = (uint8_t)parseInt(val, 0, 0, (int)GermesStrings::kGroupCount - 1);
        else if (!strcmp(key, "meshNode")) {
            // hex, как в favorites: FFFFFFFF в decimal-atoi не влезет
            char *end = nullptr;
            unsigned long v = strtoul(val, &end, 16);
            meshNode = (end && end != val) ? (uint32_t)v : 0;
        }
        else if (!strcmp(key, "poiSeq"))
            poiSeq = (uint16_t)parseInt(val, 0, 0, 65535);
        else if (!strcmp(key, "favorites")) {
            favorites.clear();
            // список hex через запятую: FAV=8fc09f98,1234abcd
            const char *p = val;
            while (*p && favorites.size() < kMaxFavorites) {
                while (*p == ',' || *p == ' ')
                    p++;
                if (!*p)
                    break;
                char *end = nullptr;
                unsigned long v = strtoul(p, &end, 16);
                if (!end || end == p)
                    break;
                if (v)
                    favorites.push_back((uint32_t)v);
                p = end;
            }
        }
    }
    f.close();
    ILOG_INFO("Germes: config loaded (ch %u/%u/%u, theme %u, orient %u)", generalCh, groupCh, announceCh, theme,
              orientation);
}

void GermesConfig::save(void) const
{
    File f = cfgFs.open(kPath, "w");
    if (!f) {
        ILOG_ERROR("Germes: cannot write config file");
        return;
    }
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
    f.printf("theme=%u\n", theme);
    f.printf("brand=%u\n", brand);
    f.printf("lang=%u\n", lang);
    f.printf("stcFamily=%u\n", stcFamily);
    f.printf("silent=%u\n", silent ? 1 : 0);
    f.printf("soundSet=%u\n", soundSet);
    f.printf("vbatScale=%u\n", vbatScale);
    f.printf("dmsClearedAt=%u\n", (unsigned)dmsClearedAt);
    f.printf("charName=%s\n", charName);
    f.printf("callsign=%s\n", callsign);
    f.printf("rank=%u\n", rank);
    f.printf("group=%u\n", group);
    f.printf("meshNode=%08x\n", (unsigned)meshNode);
    f.printf("poiSeq=%u\n", poiSeq);
    f.printf("favorites=");
    for (size_t i = 0; i < favorites.size(); i++)
        f.printf(i ? ",%08x" : "%08x", (unsigned)favorites[i]);
    f.printf("\n");
    f.close();
    ILOG_INFO("Germes: config saved");
}

void GermesConfig::loadTime(void)
{
    savedEpoch = 0;
    savedMs = 0;
    File f = cfgFs.open(kTimePath, "r");
    if (!f)
        return;
    char line[48];
    size_t n = f.readBytesUntil('\n', line, sizeof(line) - 1);
    f.close();
    line[n] = '\0';
    unsigned long ep = 0, ms = 0;
    if (sscanf(line, "%lu %lu", &ep, &ms) == 2 && ep > 1000000) {
        savedEpoch = (uint32_t)ep;
        savedMs = (uint32_t)ms;
    }
}

void GermesConfig::saveTime(uint32_t epoch, uint32_t ms) const
{
    if (epoch < 1000000)
        return; // мусор не персистим
    File f = cfgFs.open(kTimePath, "w");
    if (!f) {
        ILOG_ERROR("Germes: cannot write time file");
        return;
    }
    f.printf("%lu %lu\n", (unsigned long)epoch, (unsigned long)ms);
    f.close();
}

bool GermesConfig::checkPin(const char *pin) const
{
    return pin && !strcmp(pin, masterPin);
}

bool GermesConfig::checkUnlockPin(const char *pin) const
{
    return checkPin(pin) || (pin && GermesSecurity::validFourDigitPin(userPin) && !strcmp(pin, userPin));
}

void GermesConfig::setUserPin(const char *pin)
{
    if (GermesSecurity::validFourDigitPin(pin))
        memcpy(userPin, pin, 5);
}

void GermesConfig::setPin(const char *pin)
{
    // Новый мастер-PIN - ровно 4 цифры. Пустое/битое значение не превращаем
    // в «0000» молча: сброс на заводской PIN - это потеря защиты, а не смена.
    if (GermesSecurity::validFourDigitPin(pin))
        memcpy(masterPin, pin, 5);
}

std::string GermesConfig::meshLongName(void) const
{
    // Формат: "Позывной [ТЕГ]", лимит - 24 байта UTF-8 (прошивка обрежет лишнее).
    std::string tag = "[";
    tag += GermesStrings::kGroupTags[group < GermesStrings::kGroupCount ? group : 0];
    tag += "]";
    std::string cs = callsign;
    // Оставляем место под пробел и тег
    size_t room = 24 > tag.size() + 1 ? 24 - tag.size() - 1 : 8;
    cs = utf8Truncate(cs, room);
    if (cs.empty())
        cs = "Боец"; // пустое досье: не отправляем в эфир пустую строку
    return cs + " " + tag;
}

std::string GermesConfig::meshShortName(void) const
{
    std::string cs = callsign;
    std::string s = utf8Truncate(cs, 4);
    if (s.empty())
        s = "TRM"; // короткое имя Meshtastic: 4 байта, латиница безопаснее
    return s;
}

#endif // GERMES_UI
