#include "horizon_target.h"
#ifdef HORIZON_UI
#include "horizon/HorizonBatteryStats.h"
#include "horizon/HorizonFuel.h"
#include "util/ILog.h"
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

namespace {
constexpr const char *kStatsPath = "/horizon.battery";
constexpr const char *kTmpPath = "/horizon.battery.tmp";
constexpr uint32_t kMaxIntervalMs = 120000;
constexpr float kPhaseRate = 0.83f; // CRATE: порог против шума, %/ч
uint32_t satAdd(uint32_t a, uint32_t b) { return b > UINT32_MAX - a ? UINT32_MAX : a + b; }
}

void GmBatteryStats::finishSession(bool incomplete)
{
    if (!sessionActive) return;
    // A manual reset immediately followed by charging must not erase history.
    if (sessionSeconds) {
        lastSessionSeconds = sessionSeconds;
        lastSessionStartPct = sessionStartPct;
        lastSessionEndPct = sessionEndPct;
        lastSessionMinMv = sessionMinMv;
        lastSessionMaxMv = sessionMaxMv;
        lastSessionIncomplete = incomplete;
        if (sessions != UINT32_MAX) ++sessions;
    }
    sessionActive = false;
    sessionSeconds = 0;
    sessionStartPct = sessionEndPct = -1;
    sessionStartMv = sessionMinMv = sessionMaxMv = 0;
    dirty = true;
}

void GmBatteryStats::load(void)
{
    // Fail closed on a short read. Never replace an unreadable prior session
    // with the first sample of this boot.
    *this = GmBatteryStats{};
    if (!statsFs.exists(kStatsPath)) return;
    persistenceBlocked = true;
    File f = statsFs.open(kStatsPath, "r");
    if (!f) return;
    char line[320] = {};
    const size_t size = f.size();
    const bool complete = size && size < sizeof(line) &&
        f.read(reinterpret_cast<uint8_t *>(line), size) == size;
    f.close();
    if (!complete || memchr(line, 0, size)) return;
    size_t n = size;
    if (line[n-1] == '\n') line[--n] = 0;
    if (n && line[n-1] == '\r') line[--n] = 0;
    const bool legacy = !strncmp(line, "GMBAT1 ", 7);
    if (!legacy && strncmp(line, "GMBAT2 ", 7)) return;
    // Only the four SOC fields allow the sentinel -1. Bound all numbers
    // before conversion, including counters on a 64-bit host.
    uint32_t v[21]{};
    const char *at = line + 7;
    const size_t count = legacy ? 7 : 21;
    for (size_t i=0; i<count; ++i) {
        const char *end = strchr(at, ' ');
        if ((end == nullptr) != (i+1 == count)) return;
        if (!end) end = line+n;
        const bool pct = i==9 || i==10 || i==16 || i==17;
        if (pct && end-at==2 && at[0]=='-' && at[1]=='1') v[i]=UINT32_MAX;
        else if (!HorizonFileParsing::parseUnsigned(at,end,10,v[i]) || (pct && v[i]>100)) return;
        at = end+1;
    }
    if (v[5]>v[6] || v[6]>4500 || v[11]>4500 || v[12]>v[13] || v[13]>4500 ||
        v[14]>1 || v[18]>v[19] || v[19]>4500 || v[20]>1 ||
        (v[14] && (v[9]>100 || v[10]>100 || v[12]<2500 || v[11]<v[12] || v[11]>v[13]))) return;
    const auto soc = [](uint32_t v) { return v==UINT32_MAX ? -1 : static_cast<int>(v); };
    chargeStarts=v[0]; dischargeStarts=v[1]; chargeSeconds=v[2]; dischargeSeconds=v[3];
    charged256=v[4]; minMv=v[5]; maxMv=v[6];
    if (!legacy) {
        sessions=v[7]; sessionSeconds=v[8]; sessionStartPct=soc(v[9]); sessionEndPct=soc(v[10]);
        sessionStartMv=v[11]; sessionMinMv=v[12]; sessionMaxMv=v[13]; sessionActive=v[14];
        lastSessionSeconds=v[15]; lastSessionStartPct=soc(v[16]); lastSessionEndPct=soc(v[17]);
        lastSessionMinMv=v[18]; lastSessionMaxMv=v[19]; lastSessionIncomplete=v[20];
    }
    // Preserve the discharge session. The time base remains invalid until
    // a new sample, so off-time cannot be added, even after millis() wraps.
    if (sessionActive && sessionSeconds) firstInterval=false;
    persistenceBlocked=false;
}

bool GmBatteryStats::checkpointDue(uint32_t nowMs, uint32_t lastSaveMs, bool transition) const
{
    if (!dirty || persistenceBlocked) return false;
    if (saveFailed) return nowMs - lastSaveMs >= 30000;
    return transition || (sessionActive && firstInterval && sessionSeconds) ||
           nowMs - lastSaveMs >= (sessionActive ? 120000u : 600000u);
}

bool GmBatteryStats::save(void)
{
    if(!dirty) return true;
    if (persistenceBlocked) return false;
    HorizonCheckedTextFile::Builder file;
    file.printf(
        "GMBAT2 %lu %lu %lu %lu %lu %d %d %lu %lu %d %d %d %d %d %d %lu %d %d %d %d %d\n",
        (unsigned long)chargeStarts,(unsigned long)dischargeStarts,
        (unsigned long)chargeSeconds,(unsigned long)dischargeSeconds,
        (unsigned long)charged256,minMv,maxMv,(unsigned long)sessions,
        (unsigned long)sessionSeconds,sessionStartPct,sessionEndPct,sessionStartMv,
        sessionMinMv,sessionMaxMv,sessionActive?1:0,(unsigned long)lastSessionSeconds,
        lastSessionStartPct,lastSessionEndPct,lastSessionMinMv,lastSessionMaxMv,
        lastSessionIncomplete?1:0);
    if (!file.ok() || !HorizonCheckedTextFile::replace(statsFs, kStatsPath, kTmpPath, file.text())) {
        if (!saveFailed) ILOG_INFO("HZBAT checkpoint failed");
        stats.failures=satAdd(stats.failures,1);
        saveFailed=true;
        return false;
    }
    stats.saves=satAdd(stats.saves,1);
    saveFailed=false;
    if (sessionActive && sessionSeconds) firstInterval=false;
    dirty=false; return true;
}

bool GmBatteryStats::resetRuntime()
{
    if (persistenceBlocked) return false;
    if (!sessionActive) return save();
    GmBatteryStats reset = *this;
    reset.sessionSeconds = reset.remainderMs = 0;
    reset.plateauMs = 0;
    reset.pendingCharge = false;
    reset.lastValid = false; // the next sample starts a new interval
    reset.firstInterval = true;
    if (reset.observed == State::Discharging) reset.observed = State::Paused;
    if (lastSoc256 >= 0) reset.sessionEndPct = HorizonFuel::roundedPercent(lastSoc256);
    reset.sessionStartPct = reset.sessionEndPct;
    if (lastMv) reset.sessionStartMv = lastMv;
    reset.sessionMinMv = reset.sessionMaxMv = reset.sessionStartMv;
    reset.dirty = true;
    if (!reset.save()) {
        stats.failures = reset.stats.failures;
        return false;
    }
    *this = reset;
    return true;
}

bool GmBatteryStats::observe(int mv, int soc256, bool rateKnown, float ratePerHour,
                             uint32_t nowMs, bool usbHost)
{
    const uint32_t elapsed = nowMs - lastMs;
    if (stats.polls) {
        stats.spanMs += elapsed;
        if (elapsed > kMaxIntervalMs) stats.gaps = satAdd(stats.gaps,1);
    }
    stats.polls = satAdd(stats.polls,1);
    lastMs = nowMs;
    const bool adjacent = lastValid && elapsed && elapsed <= kMaxIntervalMs;
    const bool candidate = pendingCharge;
    pendingCharge = false;
    observed = usbHost ? State::UsbHost : State::Paused;
    const bool valid = mv >= 2500 && mv <= 4500 && soc256 >= 0 && soc256 <= 100*256;
    bool changed=false;
    if (valid) {
        if (!minMv || mv<minMv) { minMv=mv; changed=true; }
        if (mv>maxMv) { maxMv=mv; changed=true; }
    }
    if (!valid || !rateKnown) {
        uint32_t &count = valid ? stats.noRate : stats.invalid;
        count = satAdd(count,1);
        if (candidate) stats.rejected = satAdd(stats.rejected,1);
        phase=0; lastValid=false; plateauMs=0; remainderMs=0;
        dirty |= changed;
        return false;
    }
    const int pct = HorizonFuel::roundedPercent(soc256);
    const int sign = ratePerHour >= kPhaseRate ? 1 : (ratePerHour <= -kPhaseRate ? -1 : 0);
    if (!adjacent) {
        unchanged = 0;
    } else {
        if (sign * lastSign < 0) stats.reversals = satAdd(stats.reversals,1);
        if (soc256 != lastSoc256) {
            stats.cadence[unchanged] = satAdd(stats.cadence[unchanged],1);
            unchanged = 0;
        } else if (unchanged < 3) ++unchanged;
    }
    lastSign = sign;

    // CRATE may still indicate discharge when a host is supplying power.
    // During a session, corroborate a positive reading with a second
    // positive, a connected host or a rise of at least one percentage point.
    const bool pair = candidate && adjacent && sign == 1;
    if (candidate && !pair) stats.rejected = satAdd(stats.rejected,1);
    const bool rising = adjacent && soc256 - lastSoc256 >= 256;
    pendingCharge = sign == 1 && sessionActive && !usbHost && !pair && !rising;
    const int next = pendingCharge || (usbHost && sign < 0) ? 0 : sign;
    if (next == 1) observed = State::Charging;
    // Returning to an open session after a pause is not a new discharge.
    const bool transition = (next == 1 && phase != 1) || (next == -1 && !sessionActive);
    if (transition) {
        if (next == 1) {
            chargeStarts=satAdd(chargeStarts,1);
            finishSession(false);
        } else {
            firstInterval=true;
            dischargeStarts=satAdd(dischargeStarts,1);
            sessionActive=true; sessionSeconds=0; sessionStartPct=pct; sessionEndPct=pct;
            sessionStartMv=sessionMinMv=sessionMaxMv=mv;
        }
        changed=true;
    }
    if (sessionActive && next==-1) {
        if (sessionEndPct!=pct || mv<sessionMinMv || mv>sessionMaxMv) changed=true;
        sessionEndPct=pct;
        if(mv<sessionMinMv) sessionMinMv=mv;
        if(mv>sessionMaxMv) sessionMaxMv=mv;
    }
    if (phase!=next) remainderMs=0;
    const bool continuous = adjacent && (phase == next || pair);
    if (continuous && (next == 1 || (next == 0 && !candidate && !pendingCharge)))
        stats.pauseMs += elapsed;
    const bool falling = continuous && next == -1 && soc256 < lastSoc256;
    // Keep an unchanged SOC provisional. Credit it only if the whole span
    // through the next drop is short and every sample points to discharge.
    // Saturation disqualifies a long plateau, including its trailing samples.
    uint32_t confirmedMs = elapsed;
    if (continuous && next == -1 && soc256 == lastSoc256) {
        plateauMs += elapsed;
        if (plateauMs > kMaxIntervalMs) plateauMs = kMaxIntervalMs;
    } else {
        if (falling && plateauMs <= kMaxIntervalMs - elapsed) {
            confirmedMs += plateauMs;
            stats.recoveredMs += plateauMs;
        }
        plateauMs = 0;
    }
    if (falling || (continuous && next == 1)) {
        if (next == -1) {
            observed = State::Discharging;
            stats.dischargeMs += confirmedMs;
        }
        const uint32_t secs=(confirmedMs+remainderMs)/1000;
        remainderMs=(confirmedMs+remainderMs)%1000;
        uint32_t &total=next==1?chargeSeconds:dischargeSeconds;
        total=satAdd(total,secs);
        if(next==-1 && sessionActive) sessionSeconds=satAdd(sessionSeconds,secs);
        const int lastPct = HorizonFuel::roundedPercent(lastSoc256);
        if(next==1 && pct>=lastPct && pct-lastPct<=5) {
            const uint32_t delta=(uint32_t)(pct-lastPct)*256u;
            charged256=satAdd(charged256,delta);
        }
        changed=true;
    }
    lastSoc256=soc256; lastMv=mv; lastValid=true; phase=next;
    dirty|=changed;
    return transition;
}

int GmBatteryStats::remainingMinutes(int pct,bool rateKnown,float ratePerHour) const
{
    if (observed != State::Discharging) return -1;
    if(pct<=10) return 0;
    float rate=0.0f;
    // После пяти минут наблюдения и заметного изменения SOC предпочтительнее
    // фактический средний расход этой сессии, а не мгновенный CRATE.
    if(sessionActive && sessionSeconds>=300 && sessionStartPct>pct) {
        const float delta=(float)(sessionStartPct-pct);
        rate=delta*3600.0f/(float)sessionSeconds;
    } else if(rateKnown && ratePerHour<=-kPhaseRate) {
        rate=-ratePerHour;
    }
    if(rate<0.5f || rate>40.0f) return -1;
    const float minutes=((float)(pct-10)/rate)*60.0f;
    return (int)(minutes+0.5f);
}
#endif // HORIZON_UI
