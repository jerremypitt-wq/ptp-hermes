#pragma once

#include "horizon/HzDossierProfileBundle.h"

namespace HorizonProfileRuntime {
uint32_t checksum(const uint8_t *bytes, size_t length);
bool stage(uint8_t slot, const uint8_t *bytes, size_t length, uint32_t crc);
const HzDossierProfileBundle::Bundle *active();
bool readLogo(uint8_t *pixels);
const HzDossierProfileBundle::Rank *rankByIndex(uint8_t index);
const HzDossierProfileBundle::Group *groupByIndex(uint8_t index);
const char *rankLabel(const char *id);
const char *groupLabel(const char *id);
}
