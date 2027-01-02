#include "horizon_target.h"
#ifdef HORIZON_UI
#include "horizon/HorizonBatteryStats.h"
#include "horizon/HorizonCheckedTextFile.h"
#include "horizon/HorizonFileParsing.h"
#include <stdio.h>
#if defined(ARCH_PORTDUINO)
#include "PortduinoFS.h"
static fs::FS &statsFs = PortduinoFS;
#else
#include "LittleFS.h"
static fs::FS &statsFs = LittleFS;
#endif

#include <string.h>

namespace {
constexpr const char *kPath = "/horizon.uptime";
constexpr const char *kTmp = "/horizon.uptime.tmp";
constexpr uint64_t kLimit = UINT32_MAX * 1000ULL;
}

void GmDeviceRuntime::load()
{
    *this = {};
    if (!statsFs.exists(kPath)) return;
    persistenceBlocked = true;
    File f = statsFs.open(kPath, "r");
    if (!f) return;
    char line[32]{};
    const size_t n = f.size();
    const bool complete = n >= 11 && n < sizeof(line) && f.read(reinterpret_cast<uint8_t *>(line), n) == n;
    f.close();
    if (!complete || memchr(line, 0, n) || line[n-1] != '\n' || strncmp(line, "HZTIME1 ", 8)) return;
    const char *space = strchr(line + 8, ' ');
    uint32_t sec, ms;
    if (!space || !HorizonFileParsing::parseUnsigned(line + 8, space, 10, sec) ||
        !HorizonFileParsing::parseUnsigned(space + 1, line + n - 1, 10, ms) || ms > 999 ||
        (sec == UINT32_MAX && ms)) return;
    totalMs = sec * 1000ULL + ms;
    persistenceBlocked = false;
}

uint64_t GmDeviceRuntime::elapsed(uint32_t nowMs) const
{
    const uint64_t value = totalMs + uint32_t(nowMs - lastMs);
    return value < kLimit ? value : kLimit;
}

uint32_t GmDeviceRuntime::seconds(uint32_t nowMs) const
{
    return elapsed(nowMs) / 1000;
}

bool GmDeviceRuntime::commit(uint64_t value, uint32_t nowMs)
{
    if (persistenceBlocked) return false;
    char text[32];
    snprintf(text, sizeof(text), "HZTIME1 %u %u\n", unsigned(value / 1000), unsigned(value % 1000));
    saveFailed = !HorizonCheckedTextFile::replace(statsFs, kPath, kTmp, text);
    if (saveFailed) return false;
    totalMs = value;
    savedAt = lastMs = nowMs;
    return true;
}

bool GmDeviceRuntime::save(uint32_t nowMs)
{
    return commit(elapsed(nowMs), nowMs);
}

void GmDeviceRuntime::checkpoint(uint32_t nowMs)
{
    totalMs = elapsed(nowMs);
    lastMs = nowMs;
    if (nowMs - savedAt >= 60000U) save(nowMs);
}

bool GmDeviceRuntime::resetRuntime(uint32_t nowMs)
{
    // Only explicit confirmation may replace an unreadable timer.
    const bool blocked = persistenceBlocked;
    persistenceBlocked = false;
    if (commit(0, nowMs)) return true;
    persistenceBlocked = blocked;
    return false;
}
#endif
