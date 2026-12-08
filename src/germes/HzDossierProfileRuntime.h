#pragma once
#include "germes/HzDossierProfileBundle.h"
#include <stddef.h>
#include <stdint.h>

namespace HzDossierProfileRuntime {
// The portable profile is optional until the first dossier bundle is installed.
// If absent or invalid, callers retain the built-in Hermes/Horizon defaults.
bool load();
bool loaded();
const uint32_t *paletteOverride();
uint8_t rankCount();
uint8_t groupCount();
uint8_t menuCount();
const HzDossierProfileBundle::MenuSection *menuAt(uint8_t position);
const HzDossierProfileBundle::MenuSection *menuById(const char *id);
const HzDossierProfileBundle::Rank *rankAt(uint8_t position);
const HzDossierProfileBundle::Rank *rankByIndex(uint8_t legacyIndex);
const HzDossierProfileBundle::Group *groupAt(uint8_t position);
const HzDossierProfileBundle::Group *groupByIndex(uint8_t legacyIndex);
const char *rankLabel(uint8_t legacyIndex);
const char *rankId(uint8_t legacyIndex);
const char *groupLabel(uint8_t legacyIndex);
const char *groupTag(uint8_t legacyIndex);
const char *groupId(uint8_t legacyIndex);
bool rankIndexForKey(const char *key, uint8_t &legacyIndex);
bool groupIndexForKey(const char *key, uint8_t &legacyIndex);
uint8_t rankPositionForIndex(uint8_t legacyIndex);
uint8_t groupPositionForIndex(uint8_t legacyIndex);
uint8_t rankIndexAt(uint8_t position);
uint8_t groupIndexAt(uint8_t position);
uint8_t permissionMask(uint8_t legacyIndex);
uint8_t defaultRankIndex();
uint8_t defaultGroupIndex();
const char *appTitle();
const char *subtitle();
size_t rankOptionsText(char *out, size_t capacity);
size_t groupOptionsText(char *out, size_t capacity);
} // namespace HzDossierProfileRuntime

