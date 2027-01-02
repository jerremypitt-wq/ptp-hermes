#pragma once

#include "horizon/HzDossierProfileBundle.h"
#include <string>
#include <vector>

namespace HorizonProfileRuntime {
uint32_t checksum(const uint8_t *bytes, size_t length);
bool stage(uint8_t slot, const uint8_t *bytes, size_t length, uint32_t crc);
const HzDossierProfileBundle::Bundle *active();
bool readLogo(uint8_t *pixels);
const HzDossierProfileBundle::Rank *rankByIndex(uint8_t index);
const HzDossierProfileBundle::Group *groupByIndex(uint8_t index);
const char *rankLabel(const char *id);
const char *groupLabel(const char *id);
std::string characterRankKey();
std::string characterGroupKey();
const char *characterRankLabel();
const char *characterGroupLabel();
const char *characterGroupTag();
uint8_t permissionRankForKey(const std::string &key);
uint8_t characterPermissionRank();
struct CharacterOption {
    std::string id;
    const char *label;
    uint8_t index;
};
std::vector<CharacterOption> characterRankOptions();
std::vector<CharacterOption> characterGroupOptions();
}
