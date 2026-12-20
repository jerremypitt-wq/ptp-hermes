#pragma once

// Allocation-free validator for the HZDP v4–v7 dossier, branding, navigation and palette bundle.
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace HzDossierProfileBundle {
static const uint8_t VERSION = 5;
static const uint8_t LEGACY_VERSION = 4;
static const uint8_t LOGO_VERSION = 6;
static const uint8_t MENU_ICON_VERSION = 7;
static const uint8_t POINT_TYPES_VERSION = 8;
static constexpr uint16_t LogoWidth = 113;
static constexpr uint16_t LogoHeight = 132;
static constexpr size_t LogoBytes = 256 * 4 + LogoWidth * LogoHeight;
enum class LogoMode : uint8_t { Legacy, Hidden, Horizon, Custom };
static const uint8_t MAX_THEMES = 64;
static const size_t MAX_BYTES = 12288 + 2 + LogoBytes;
static const uint8_t MAX_RANKS = 64;
static const uint8_t MAX_GROUPS = 15;

struct Rank {
    uint8_t legacyIndex;
    uint8_t permissions;
    uint8_t idLength;
    uint8_t labelLength;
    char id[64];
    char label[49];
};
struct Group {
    uint8_t legacyIndex;
    uint8_t idLength;
    uint8_t labelLength;
    uint8_t tagLength;
    char id[97];
    char label[49];
    char tag[13];
};
struct MenuSection {
    uint8_t position;
    uint8_t idLength;
    uint8_t labelLength;
    uint8_t iconLength;
    char id[64];
    char label[49];
    char icon[49];
};
struct Theme {
    char name[49];
    uint32_t palette[16];
};
struct Bundle {
    char profileId[97];
    char appTitle[81];
    char subtitle[121];
    uint8_t rankCount;
    uint8_t groupCount;
    uint8_t menuCount;
    uint8_t defaultRankIndex;
    uint8_t defaultGroupIndex;
    bool hasPalette;
    LogoMode logoMode;
    uint8_t menuIconSet;
    bool hasPointTypes;
    char pointTypes[5][49];
    uint16_t logoOffset;
    uint8_t themeCount;
    Theme themes[MAX_THEMES];
    char paletteThemeId[64];
    char paletteVariant[17];
    uint32_t palette[16]; // bg..tileEnd, in HorizonPalette member order
    Rank ranks[MAX_RANKS];
    Group groups[MAX_GROUPS];
    MenuSection menu[32];
};

inline bool utf8(const uint8_t *data, size_t length, size_t maximum)
{
    if (!data || length == 0 || length > maximum) return false;
    size_t i = 0;
    while (i < length) {
        const uint8_t a = data[i++];
        if (a == 0 || a < 0x20 || a == 0x7F) return false;
        if (a < 0x80) continue;
        uint32_t cp = 0;
        uint8_t extra = 0;
        if (a >= 0xC2 && a <= 0xDF) { cp = a & 0x1Fu; extra = 1; }
        else if (a >= 0xE0 && a <= 0xEF) { cp = a & 0x0Fu; extra = 2; }
        else if (a >= 0xF0 && a <= 0xF4) { cp = a & 0x07u; extra = 3; }
        else return false;
        if (i + extra > length) return false;
        for (uint8_t n = 0; n < extra; ++n) {
            const uint8_t b = data[i++];
            if ((b & 0xC0u) != 0x80u) return false;
            cp = (cp << 6) | (b & 0x3Fu);
        }
        if ((extra == 1 && cp < 0x80u) ||
            (extra == 2 && cp < 0x800u) ||
            (extra == 3 && cp < 0x10000u) ||
            (cp >= 0xD800u && cp <= 0xDFFFu) || cp > 0x10FFFFu)
            return false;
    }
    return true;
}

inline bool profileIdValid(const uint8_t *data, size_t length)
{
    if (!data || length < 3 || length > 96) return false;
    for (size_t i = 0; i < length; ++i) {
        const uint8_t c = data[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '.' || c == '_' || c == '-')) return false;
    }
    return (data[0] >= 'a' && data[0] <= 'z') ||
           (data[0] >= '0' && data[0] <= '9');
}

inline bool optionIdValid(const uint8_t *data, size_t length)
{
    if (!data || length == 0 || length > 63) return false;
    for (size_t i = 0; i < length; ++i) {
        const uint8_t c = data[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '.' || c == '_' || c == '-')) return false;
    }
    return (data[0] >= 'a' && data[0] <= 'z') ||
           (data[0] >= '0' && data[0] <= '9');
}

inline bool menuIdValid(const uint8_t *data, size_t length)
{
    static const char *ids[] = {"chat.general", "chat.group", "chat.announcements",
                                "contacts", "chats.open", "dossier", "maps"};
    for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); ++i)
        if (strlen(ids[i]) == length && memcmp(data, ids[i], length) == 0) return true;
    return false;
}
inline bool menuIconValid(const uint8_t *data, size_t length)
{
    static const char *icons[] = {"chat", "users", "megaphone", "contacts",
                                  "messages", "dossier", "settings", "map"};
    for (size_t i = 0; i < sizeof(icons) / sizeof(icons[0]); ++i)
        if (strlen(icons[i]) == length && memcmp(data, icons[i], length) == 0) return true;
    return false;
}

inline bool parse(const uint8_t *data, size_t length, Bundle &out)
{
    if (!data || length < 11 || length > MAX_BYTES) return false;
    if (memcmp(data, "HZDP", 4) != 0 || data[4] < LEGACY_VERSION || data[4] > POINT_TYPES_VERSION) return false;
    const uint8_t rankCount = data[5];
    const uint8_t groupCount = data[6];
    const uint8_t profileLength = data[7];
    const uint8_t titleLength = data[8];
    const uint8_t subtitleLength = data[9];
    const uint8_t menuCount = data[10];
    if (rankCount == 0 || rankCount > MAX_RANKS ||
        groupCount == 0 || groupCount > MAX_GROUPS || menuCount == 0 || menuCount > 32 ||
        profileLength < 3 || profileLength > 96 ||
        titleLength == 0 || titleLength > 80 || subtitleLength > 120 ||
        static_cast<size_t>(11 + profileLength + titleLength + subtitleLength + 2) > length ||
        !profileIdValid(data + 11, profileLength)) return false;

    size_t offset = 11;
    memset(&out, 0, sizeof(out));
    memcpy(out.profileId, data + offset, profileLength);
    offset += profileLength;
    if (!utf8(data + offset, titleLength, 80)) return false;
    memcpy(out.appTitle, data + offset, titleLength);
    out.appTitle[titleLength] = '\0';
    offset += titleLength;
    if (subtitleLength && !utf8(data + offset, subtitleLength, 120)) return false;
    if (subtitleLength) memcpy(out.subtitle, data + offset, subtitleLength);
    out.subtitle[subtitleLength] = '\0';
    offset += subtitleLength;
    out.menuCount = menuCount;
    for (uint8_t i = 0; i < menuCount; ++i) {
        if (offset + 4 > length) return false;
        MenuSection &section = out.menu[i];
        section.position = data[offset++];
        section.idLength = data[offset++];
        section.labelLength = data[offset++];
        section.iconLength = data[offset++];
        if (section.position > 31 || section.position == 6 ||
            section.idLength == 0 || section.idLength > 63 ||
            section.labelLength == 0 || section.labelLength > 48 ||
            section.iconLength == 0 || section.iconLength > 48 ||
            offset + section.idLength + section.labelLength + section.iconLength > length ||
            !menuIdValid(data + offset, section.idLength) ||
            !utf8(data + offset + section.idLength, section.labelLength, 48) ||
            !menuIconValid(data + offset + section.idLength + section.labelLength, section.iconLength))
            return false;
        for (uint8_t j = 0; j < i; ++j) {
            if (out.menu[j].position == section.position ||
                (out.menu[j].idLength == section.idLength &&
                 memcmp(out.menu[j].id, data + offset, section.idLength) == 0))
                return false;
        }
        memcpy(section.id, data + offset, section.idLength);
        section.id[section.idLength] = '\0';
        offset += section.idLength;
        memcpy(section.label, data + offset, section.labelLength);
        section.label[section.labelLength] = '\0';
        offset += section.labelLength;
        memcpy(section.icon, data + offset, section.iconLength);
        section.icon[section.iconLength] = '\0';
        offset += section.iconLength;
    }
    if (offset + 2 > length) return false;
    const uint8_t themeIdLength = data[offset++];
    const uint8_t variantLength = data[offset++];
    if (themeIdLength == 0 || themeIdLength > 63 || variantLength == 0 || variantLength > 16 ||
        offset + themeIdLength + variantLength + 48 + 2 > length ||
        !optionIdValid(data + offset, themeIdLength)) return false;
    memcpy(out.paletteThemeId, data + offset, themeIdLength);
    out.paletteThemeId[themeIdLength] = '\0';
    offset += themeIdLength;
    for (uint8_t i = 0; i < variantLength; ++i) {
        const uint8_t c = data[offset + i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) return false;
        out.paletteVariant[i] = static_cast<char>(c);
    }
    out.paletteVariant[variantLength] = '\0';
    offset += variantLength;
    for (uint8_t i = 0; i < 16; ++i) {
        out.palette[i] = (static_cast<uint32_t>(data[offset]) << 16) |
                         (static_cast<uint32_t>(data[offset + 1]) << 8) |
                         static_cast<uint32_t>(data[offset + 2]);
        offset += 3;
    }
    out.hasPalette = true;
    out.defaultRankIndex = data[offset++];
    out.defaultGroupIndex = data[offset++];
    out.rankCount = rankCount;
    out.groupCount = groupCount;

    bool defaultRankFound = false;
    bool defaultGroupFound = false;
    for (uint8_t i = 0; i < rankCount; ++i) {
        if (offset + 4 > length) return false;
        Rank &rank = out.ranks[i];
        rank.legacyIndex = data[offset++];
        rank.permissions = data[offset++];
        rank.idLength = data[offset++];
        rank.labelLength = data[offset++];
        if ((rank.permissions & 0xF0u) != 0 ||
            offset + rank.idLength + rank.labelLength > length ||
            !optionIdValid(data + offset, rank.idLength) ||
            !utf8(data + offset + rank.idLength, rank.labelLength, 48)) return false;
        for (uint8_t j = 0; j < i; ++j)
            if (out.ranks[j].legacyIndex == rank.legacyIndex) return false;
        for (uint8_t j = 0; j < i; ++j)
            if (out.ranks[j].idLength == rank.idLength &&
                memcmp(out.ranks[j].id, data + offset, rank.idLength) == 0) return false;
        memcpy(rank.id, data + offset, rank.idLength);
        rank.id[rank.idLength] = '\0';
        offset += rank.idLength;
        memcpy(rank.label, data + offset, rank.labelLength);
        rank.label[rank.labelLength] = '\0';
        offset += rank.labelLength;
        if (rank.legacyIndex == out.defaultRankIndex) defaultRankFound = true;
    }

    for (uint8_t i = 0; i < groupCount; ++i) {
        if (offset + 4 > length) return false;
        Group &group = out.groups[i];
        group.legacyIndex = data[offset++];
        group.idLength = data[offset++];
        group.labelLength = data[offset++];
        group.tagLength = data[offset++];
        if (offset + group.idLength + group.labelLength + group.tagLength > length ||
            !optionIdValid(data + offset, group.idLength) ||
            !utf8(data + offset + group.idLength, group.labelLength, 48) ||
            !utf8(data + offset + group.idLength + group.labelLength, group.tagLength, 12)) return false;
        for (uint8_t j = 0; j < i; ++j)
            if (out.groups[j].legacyIndex == group.legacyIndex) return false;
        for (uint8_t j = 0; j < i; ++j)
            if (out.groups[j].idLength == group.idLength &&
                memcmp(out.groups[j].id, data + offset, group.idLength) == 0) return false;
        memcpy(group.id, data + offset, group.idLength);
        group.id[group.idLength] = '\0';
        offset += group.idLength;
        memcpy(group.label, data + offset, group.labelLength);
        group.label[group.labelLength] = '\0';
        offset += group.labelLength;
        memcpy(group.tag, data + offset, group.tagLength);
        group.tag[group.tagLength] = '\0';
        offset += group.tagLength;
        if (group.legacyIndex == out.defaultGroupIndex) defaultGroupFound = true;
    }
    if (data[4] >= VERSION) {
        if (offset >= length || !data[offset] || data[offset] > MAX_THEMES) return false;
        out.themeCount = data[offset++];
        for (size_t t = 0; t < out.themeCount; ++t) {
            if (offset >= length) return false;
            const size_t nameLength = data[offset++];
            auto &theme = out.themes[t];
            if (offset + nameLength + 48 > length ||
                !utf8(data + offset, nameLength, sizeof(theme.name) - 1)) return false;
            memcpy(theme.name, data + offset, nameLength);
            theme.name[nameLength] = '\0';
            offset += nameLength;
            for (auto &color : theme.palette) {
                color = (static_cast<uint32_t>(data[offset]) << 16) |
                        (static_cast<uint32_t>(data[offset + 1]) << 8) | data[offset + 2];
                offset += 3;
            }
        }
    }
    if (data[4] == POINT_TYPES_VERSION) {
        for (unsigned i = 0; i < 5; ++i) {
            if (offset >= length) return false;
            const size_t n = data[offset++];
            if (!n) continue;
            if (offset + n > length || !utf8(data + offset, n, 48) ||
                memchr(data + offset, '|', n) || data[offset] == ' ' || data[offset+n-1] == ' ') return false;
            memcpy(out.pointTypes[i], data + offset, n);
            offset += n;
            for (unsigned j = 0; j < i; ++j)
                if (!strcmp(out.pointTypes[i], out.pointTypes[j])) return false;
            out.hasPointTypes = true;
        }
        if (!out.hasPointTypes) return false;
    }
    if (offset > 12288) return false;
    if (data[4] >= LOGO_VERSION) {
        const uint8_t minimum = data[4] == LOGO_VERSION ? uint8_t(LogoMode::Hidden) : uint8_t(LogoMode::Legacy);
        if (offset >= length || data[offset] < minimum || data[offset] > uint8_t(LogoMode::Custom)) return false;
        out.logoMode = static_cast<LogoMode>(data[offset++]);
        if (out.logoMode == LogoMode::Custom) {
            const size_t iconBytes = data[4] >= MENU_ICON_VERSION ? 1 : 0;
            if (length - offset != LogoBytes + iconBytes) return false;
            out.logoOffset = static_cast<uint16_t>(offset);
            offset += LogoBytes;
        }
    }
    if (data[4] >= MENU_ICON_VERSION) {
        if (offset >= length || (!data[offset] && data[4] == MENU_ICON_VERSION) || data[offset] > 3) return false;
        out.menuIconSet = data[offset++];
    }
    if (offset != length || !defaultRankFound || !defaultGroupFound) return false;
    return true;
}
} // namespace HzDossierProfileBundle
