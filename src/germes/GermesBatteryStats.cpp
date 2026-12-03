#include "germes_target.h"
// ПТК «Гермес» - хранение наблюдений за батареей (см. GermesBatteryStats.h).
#ifdef GERMES_UI

#include "germes/GermesBatteryStats.h"
#include "util/ILog.h"
#include <stdio.h>

#if defined(ARCH_PORTDUINO)
#include "PortduinoFS.h"
static fs::FS &statsFs = PortduinoFS;
#else
#include "LittleFS.h"
static fs::FS &statsFs = LittleFS;
#endif

namespace {
constexpr const char *kStatsPath = "/germes.battery";
constexpr const char *kTmpPath = "/germes.battery.tmp";
// Шаг фазы: CRATE в единицах 0.208 %/час. ±4 единицы ≈ 0.83 %/ч - порог,
// ниже которого шум MAX17048 неотличим от «стоит на месте».
constexpr int16_t kPhaseRate = 4;
} // namespace

void GmBatteryStats::load(void)
{
    File f = statsFs.open(kStatsPath, "r");
    if (!f)
        return;
    // Файл читаем одной строкой: формат однострочный, чужие хвосты игнорируем.
    char line[160] = {};
    size_t n = f.readBytesUntil('\n', line, sizeof(line) - 1);
    f.close();
    line[n] = '\0';
    unsigned long cs = 0, ds = 0, ct = 0, dt = 0, soc = 0;
    int lo = 0, hi = 0;
    if (sscanf(line, "GMBAT1 %lu %lu %lu %lu %lu %d %d", &cs, &ds, &ct, &dt, &soc, &lo, &hi) != 7 ||
        lo < 0 || lo > 5000 || hi < lo || hi > 5000) {
        // Повреждённую статистику не грузим: лучше «нет данных», чем враки.
        ILOG_INFO("Germes: battery stats damaged, ignored");
        return;
    }
    chargeStarts = (uint32_t)cs;
    dischargeStarts = (uint32_t)ds;
    chargeSeconds = (uint32_t)ct;
    dischargeSeconds = (uint32_t)dt;
    charged256 = (uint32_t)soc;
    minMv = lo;
    maxMv = hi;
    dirty = false;
}

bool GmBatteryStats::save(void)
{
    if (!dirty)
        return true;
    // Пишем во временный файл и подменяем: обрыв питания посреди записи не
    // должен оставить полупустой файл вместо старых наблюдений.
    File f = statsFs.open(kTmpPath, "w");
    if (!f)
        return false;
    size_t n = f.printf("GMBAT1 %lu %lu %lu %lu %lu %d %d\n", (unsigned long)chargeStarts,
                        (unsigned long)dischargeStarts, (unsigned long)chargeSeconds,
                        (unsigned long)dischargeSeconds, (unsigned long)charged256, minMv, maxMv);
    f.flush();
    f.close();
    if (n == 0 || !statsFs.rename(kTmpPath, kStatsPath)) {
        statsFs.remove(kTmpPath); // мусорный временный файл не копим
        return false;             // старый файл при неудаче не трогаем
    }
    dirty = false;
    return true;
}

bool GmBatteryStats::observe(int mv, int pct, bool rateKnown, float ratePerHour, uint32_t nowMs)
{
    if (mv < 0) {
        // Топливомер молчит: фазу сбрасываем, но накопленное не обнуляем -
        // пропуск связи не повод «забыть» наблюдения.
        phase = 0;
        lastValid = false;
        return false;
    }
    bool changed = false;
    if (minMv == 0 || mv < minMv) {
        minMv = mv;
        changed = true;
    }
    if (mv > maxMv) {
        maxMv = mv;
        changed = true;
    }
    if (!rateKnown) {
        phase = 0;
        lastValid = false;
        dirty |= changed;
        return false;
    }

    int next = ratePerHour >= 0.83f ? 1 : (ratePerHour <= -0.83f ? -1 : 0);
    bool transition = next != 0 && phase != next;
    if (transition) {
        if (next == 1 && chargeStarts != UINT32_MAX)
            ++chargeStarts;
        if (next == -1 && dischargeStarts != UINT32_MAX)
            ++dischargeStarts;
        changed = true;
    }
    // Время и проценты копим только на двух подряд валидных замерах одной
    // фазы, без пробела больше 2 минут и без скачка SOC > 5% за опрос:
    // иначе «циклы» нарисуются из воздуха.
    if (lastValid && phase == next && next != 0 && nowMs > lastMs && nowMs - lastMs <= 120000) {
        uint32_t secs = (nowMs - lastMs) / 1000;
        uint32_t &total = next == 1 ? chargeSeconds : dischargeSeconds;
        total = secs > UINT32_MAX - total ? UINT32_MAX : total + secs;
        if (next == 1 && pct >= lastPct && pct - lastPct <= 5) {
            uint32_t delta = (uint32_t)(pct - lastPct) * 256u;
            charged256 = delta > UINT32_MAX - charged256 ? UINT32_MAX : charged256 + delta;
        }
        changed = true;
    }
    lastMs = nowMs;
    lastPct = pct;
    lastValid = true;
    phase = next;
    dirty |= changed;
    return transition;
}

#endif // GERMES_UI
