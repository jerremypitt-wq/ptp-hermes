#include "horizon_target.h"
#ifdef HORIZON_UI

#include "horizon/HorizonProfileRuntime.h"
#include "horizon/HorizonConfig.h"
#include <vector>
#if defined(ARCH_PORTDUINO)
#include "PortduinoFS.h"
static auto &profileFs = PortduinoFS;
#else
#include "LittleFS.h"
static auto &profileFs = LittleFS;
#endif

namespace HorizonProfileRuntime {
namespace {
constexpr const char *paths[] = {"/horizon.profile.a", "/horizon.profile.b"};
HzDossierProfileBundle::Bundle profile;

uint8_t loadedSlot = 0xff;
uint32_t loadedCrc = 0;
bool valid = false;

bool verifySlot(uint8_t slot, const uint8_t *expected, size_t length)
{
    auto file = profileFs.open(paths[slot], "r");
    if (!file || file.size() != length) return false;
    uint8_t buffer[128];
    while (length) {
        const size_t count = length < sizeof(buffer) ? length : sizeof(buffer);
        if (file.read(buffer, count) != count || memcmp(expected, buffer, count) != 0) return false;
        expected += count;
        length -= count;
    }
    return true;
}

}

uint32_t checksum(const uint8_t *bytes, size_t length)
{
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < length; ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? UINT32_C(0xedb88320) : 0);
    }
    return ~crc;
}

bool stage(uint8_t slot, const uint8_t *bytes, size_t length, uint32_t crc)
{
    if (slot >= 2 || length > HzDossierProfileBundle::MAX_BYTES || checksum(bytes, length) != crc)
        return false;
    // Validate before touching flash. The active slot remains available on failure.
    static HzDossierProfileBundle::Bundle candidate;
    if (!HzDossierProfileBundle::parse(bytes, length, candidate)) return false;
    auto file = profileFs.open(paths[slot], "w");
    if (!file) return false;
    const bool written = file.write(bytes, length) == length;
    file.flush();
    file.close();
    return written && verifySlot(slot, bytes, length);
}

const HzDossierProfileBundle::Bundle *active()
{
    const auto &config = HorizonConfig::instance();
    const uint8_t slot = config.profileSlot;
    if (slot >= 2) return nullptr;
    if (slot != loadedSlot || config.profileCrc != loadedCrc) {
        loadedSlot = slot;
        loadedCrc = config.profileCrc;
        valid = false;
        auto file = profileFs.open(paths[slot], "r");
        const size_t length = file ? file.size() : 0;
        if (length && length <= HzDossierProfileBundle::MAX_BYTES) {
            std::vector<uint8_t> bytes(length);
            valid = file.read(bytes.data(), length) == length &&
                    checksum(bytes.data(), length) == loadedCrc &&
                    HzDossierProfileBundle::parse(bytes.data(), length, profile);
        }
    }
    return valid ? &profile : nullptr;
}

bool readLogo(uint8_t *pixels)
{
    const auto *bundle = active();
    if (!pixels || !bundle || bundle->logoMode != HzDossierProfileBundle::LogoMode::Custom) return false;
    auto file = profileFs.open(paths[loadedSlot], "r");
    return file && file.seek(bundle->logoOffset) &&
           file.read(pixels, HzDossierProfileBundle::LogoBytes) == HzDossierProfileBundle::LogoBytes;
}

const HzDossierProfileBundle::Rank *rankByIndex(uint8_t index)
{
    const auto *bundle = active();
    if (bundle)
        for (size_t i = 0; i < bundle->rankCount; ++i)
            if (bundle->ranks[i].legacyIndex == index) return &bundle->ranks[i];
    return nullptr;
}

const HzDossierProfileBundle::Group *groupByIndex(uint8_t index)
{
    const auto *bundle = active();
    if (bundle)
        for (size_t i = 0; i < bundle->groupCount; ++i)
            if (bundle->groups[i].legacyIndex == index) return &bundle->groups[i];
    return nullptr;
}

const char *rankLabel(const char *id)
{
    const auto *bundle = active();
    if (bundle && id)
        for (size_t i = 0; i < bundle->rankCount; ++i)
            if (!strcmp(bundle->ranks[i].id, id)) return bundle->ranks[i].label;
    return nullptr;
}

const char *groupLabel(const char *id)
{
    const auto *bundle = active();
    if (bundle && id)
        for (size_t i = 0; i < bundle->groupCount; ++i)
            if (!strcmp(bundle->groups[i].id, id)) return bundle->groups[i].label;
    return nullptr;
}
}
#endif
