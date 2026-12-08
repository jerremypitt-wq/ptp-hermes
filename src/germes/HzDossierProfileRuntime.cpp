#include "germes_target.h"
#ifdef GERMES_UI

#include "germes/HzDossierProfileRuntime.h"
#include <stdio.h>
#include <string.h>

#if defined(ARCH_PORTDUINO)
#include "PortduinoFS.h"
static fs::FS &profileFs = PortduinoFS;
#else
#include "LittleFS.h"
static fs::FS &profileFs = LittleFS;
#endif

namespace HzDossierProfileRuntime {
namespace {
uint8_t profileBytes[HzDossierProfileBundle::MAX_BYTES];
HzDossierProfileBundle::Bundle activeBundle;
bool attempted = false;
bool active = false;

const HzDossierProfileBundle::Rank *findRank(uint8_t index)
{
    if (!active) return nullptr;
    for (uint8_t i = 0; i < activeBundle.rankCount; ++i)
        if (activeBundle.ranks[i].legacyIndex == index) return &activeBundle.ranks[i];
    return nullptr;
}
const HzDossierProfileBundle::Group *findGroup(uint8_t index)
{
    if (!active) return nullptr;
    for (uint8_t i = 0; i < activeBundle.groupCount; ++i)
        if (activeBundle.groups[i].legacyIndex == index) return &activeBundle.groups[i];
    return nullptr;
}
size_t optionsText(char *out, size_t capacity, bool ranks)
{
    if (!out || capacity == 0) return 0;
    out[0] = '\0';
    if (!active) return 0;
    const uint8_t count = ranks ? activeBundle.rankCount : activeBundle.groupCount;
    size_t used = 0;
    for (uint8_t i = 0; i < count; ++i) {
        const char *label = ranks ? activeBundle.ranks[i].label : activeBundle.groups[i].label;
        const int n = snprintf(out + used, capacity - used, "%s%s", i ? "\n" : "", label);
        if (n < 0 || static_cast<size_t>(n) >= capacity - used) {
            out[0] = '\0';
            return 0;
        }
        used += static_cast<size_t>(n);
    }
    return used;
}
} // namespace

bool load()
{
    attempted = true;
    active = false;
    File file = profileFs.open("/horizon.profile", "r");
    if (!file) return false;
    const size_t size = file.size();
    if (size < 10 || size > sizeof(profileBytes)) {
        file.close();
        return false;
    }
    const size_t read = file.read(profileBytes, size);
    file.close();
    if (read != size) return false;
    active = HzDossierProfileBundle::parse(profileBytes, size, activeBundle);
    return active;
}
bool loaded()
{
    if (!attempted) load();
    return active;
}
const uint32_t *paletteOverride()
{
    return loaded() && activeBundle.hasPalette ? activeBundle.palette : nullptr;
}
uint8_t rankCount() { return loaded() ? activeBundle.rankCount : 0; }
uint8_t groupCount() { return loaded() ? activeBundle.groupCount : 0; }
uint8_t menuCount() { return loaded() ? activeBundle.menuCount : 0; }
const HzDossierProfileBundle::MenuSection *menuAt(uint8_t position)
{
    if (!loaded()) return nullptr;
    for (uint8_t i = 0; i < activeBundle.menuCount; ++i)
        if (activeBundle.menu[i].position == position) return &activeBundle.menu[i];
    return nullptr;
}
const HzDossierProfileBundle::MenuSection *menuById(const char *id)
{
    if (!id || !loaded()) return nullptr;
    for (uint8_t i = 0; i < activeBundle.menuCount; ++i)
        if (!strcmp(activeBundle.menu[i].id, id)) return &activeBundle.menu[i];
    return nullptr;
}
const HzDossierProfileBundle::Rank *rankAt(uint8_t position)
{
    return loaded() && position < activeBundle.rankCount ? &activeBundle.ranks[position] : nullptr;
}
const HzDossierProfileBundle::Rank *rankByIndex(uint8_t index) { return loaded() ? findRank(index) : nullptr; }
const HzDossierProfileBundle::Group *groupAt(uint8_t position)
{
    return loaded() && position < activeBundle.groupCount ? &activeBundle.groups[position] : nullptr;
}
const HzDossierProfileBundle::Group *groupByIndex(uint8_t index) { return loaded() ? findGroup(index) : nullptr; }
const char *rankLabel(uint8_t index) { const auto *v = rankByIndex(index); return v ? v->label : nullptr; }
const char *rankId(uint8_t index) { const auto *v = rankByIndex(index); return v ? v->id : nullptr; }
const char *groupLabel(uint8_t index) { const auto *v = groupByIndex(index); return v ? v->label : nullptr; }
const char *groupTag(uint8_t index) { const auto *v = groupByIndex(index); return v ? v->tag : nullptr; }
const char *groupId(uint8_t index) { const auto *v = groupByIndex(index); return v ? v->id : nullptr; }

bool rankIndexForKey(const char *key, uint8_t &index)
{
    if (!key || !loaded()) return false;
    for (uint8_t i = 0; i < activeBundle.rankCount; ++i)
        if (!strcmp(key, activeBundle.ranks[i].id)) {
            index = activeBundle.ranks[i].legacyIndex;
            return true;
        }
    return false;
}
bool groupIndexForKey(const char *key, uint8_t &index)
{
    if (!key || !loaded()) return false;
    for (uint8_t i = 0; i < activeBundle.groupCount; ++i)
        if (!strcmp(key, activeBundle.groups[i].id)) {
            index = activeBundle.groups[i].legacyIndex;
            return true;
        }
    return false;
}
uint8_t rankPositionForIndex(uint8_t index)
{
    if (loaded())
        for (uint8_t i = 0; i < activeBundle.rankCount; ++i)
            if (activeBundle.ranks[i].legacyIndex == index) return i;
    return 0;
}
uint8_t groupPositionForIndex(uint8_t index)
{
    if (loaded())
        for (uint8_t i = 0; i < activeBundle.groupCount; ++i)
            if (activeBundle.groups[i].legacyIndex == index) return i;
    return 0;
}
uint8_t rankIndexAt(uint8_t position)
{
    const auto *v = rankAt(position);
    return v ? v->legacyIndex : 0;
}
uint8_t groupIndexAt(uint8_t position)
{
    const auto *v = groupAt(position);
    return v ? v->legacyIndex : 0;
}
uint8_t permissionMask(uint8_t index)
{
    const auto *v = rankByIndex(index);
    return v ? v->permissions : 0;
}
uint8_t defaultRankIndex() { return loaded() ? activeBundle.defaultRankIndex : 0; }
uint8_t defaultGroupIndex() { return loaded() ? activeBundle.defaultGroupIndex : 0; }
const char *appTitle() { return loaded() && activeBundle.appTitle[0] ? activeBundle.appTitle : nullptr; }
const char *subtitle() { return loaded() && activeBundle.subtitle[0] ? activeBundle.subtitle : nullptr; }
size_t rankOptionsText(char *out, size_t capacity) { return optionsText(out, capacity, true); }
size_t groupOptionsText(char *out, size_t capacity) { return optionsText(out, capacity, false); }
} // namespace HzDossierProfileRuntime

#endif
