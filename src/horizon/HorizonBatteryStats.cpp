#include "horizon_target.h"
#ifdef HORIZON_UI
#include "horizon/HorizonBatteryStats.h"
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
constexpr const char *kStatsPath = "/horizon.battery";
constexpr const char *kTmpPath = "/horizon.battery.tmp";
constexpr float kPhaseRate = 0.83f; // CRATE: порог против шума, %/ч
uint32_t satAdd(uint32_t a, uint32_t b) { return b > UINT32_MAX - a ? UINT32_MAX : a + b; }
}

void GmBatteryStats::finishSession(bool incomplete)
{
    if (!sessionActive) return;
    lastSessionSeconds = sessionSeconds;
    lastSessionStartPct = sessionStartPct;
    lastSessionEndPct = sessionEndPct;
    lastSessionMinMv = sessionMinMv;
    lastSessionMaxMv = sessionMaxMv;
    lastSessionIncomplete = incomplete;
    if (sessions != UINT32_MAX) ++sessions;
    sessionActive = false;
    sessionSeconds = 0;
    sessionStartPct = sessionEndPct = -1;
    sessionStartMv = sessionMinMv = sessionMaxMv = 0;
    dirty = true;
}

void GmBatteryStats::load(void)
{
    File f = statsFs.open(kStatsPath, "r");
    if (!f) return;
    char line[320] = {};
    size_t n = f.readBytesUntil('\n', line, sizeof(line) - 1);
    f.close();
    line[n] = '\0';

    unsigned long cs=0, ds=0, ct=0, dt=0, soc=0;
    int lo=0, hi=0;
    if (sscanf(line, "GMBAT1 %lu %lu %lu %lu %lu %d %d",
               &cs,&ds,&ct,&dt,&soc,&lo,&hi) == 7) {
        chargeStarts=cs; dischargeStarts=ds; chargeSeconds=ct; dischargeSeconds=dt;
        charged256=soc; minMv=lo; maxMv=hi; dirty=false; return;
    }

    unsigned long sessionsIn=0, sessionSecsIn=0, lastSecsIn=0;
    int startPctIn=-1, endPctIn=-1, startMvIn=0, sessionMinIn=0, sessionMaxIn=0;
    int activeIn=0, lastStartIn=-1, lastEndIn=-1, lastMinIn=0, lastMaxIn=0, incompleteIn=0;
    const int fields=sscanf(line,
        "GMBAT2 %lu %lu %lu %lu %lu %d %d %lu %lu %d %d %d %d %d %d %lu %d %d %d %d %d",
        &cs,&ds,&ct,&dt,&soc,&lo,&hi,&sessionsIn,&sessionSecsIn,
        &startPctIn,&endPctIn,&startMvIn,&sessionMinIn,&sessionMaxIn,&activeIn,
        &lastSecsIn,&lastStartIn,&lastEndIn,&lastMinIn,&lastMaxIn,&incompleteIn);
    if(fields!=21 || lo<0 || lo>4500 || hi<lo || hi>4500 ||
       startPctIn < -1 || startPctIn > 100 || endPctIn < -1 || endPctIn > 100 ||
       lastStartIn < -1 || lastStartIn > 100 || lastEndIn < -1 || lastEndIn > 100) {
        ILOG_INFO("Horizon: battery stats damaged, ignored");
        return;
    }
    chargeStarts=cs; dischargeStarts=ds; chargeSeconds=ct; dischargeSeconds=dt;
    charged256=soc; minMv=lo; maxMv=hi; sessions=sessionsIn;
    sessionSeconds=sessionSecsIn; sessionStartPct=startPctIn; sessionEndPct=endPctIn;
    sessionStartMv=startMvIn; sessionMinMv=sessionMinIn; sessionMaxMv=sessionMaxIn;
    sessionActive=(activeIn!=0); lastSessionSeconds=lastSecsIn;
    lastSessionStartPct=lastStartIn; lastSessionEndPct=lastEndIn;
    lastSessionMinMv=lastMinIn; lastSessionMaxMv=lastMaxIn;
    lastSessionIncomplete=(incompleteIn!=0);
    dirty=false;
    // После перезапуска не засчитываем время выключения. Закрываем сохранённую
    // сессию как неполную; новая начнётся после подтверждённого CRATE-разряда.
    if(sessionActive) finishSession(true);
}

bool GmBatteryStats::save(void)
{
    if(!dirty) return true;
    File f=statsFs.open(kTmpPath,"w");
    if(!f) return false;
    size_t n=f.printf(
        "GMBAT2 %lu %lu %lu %lu %lu %d %d %lu %lu %d %d %d %d %d %d %lu %d %d %d %d %d\n",
        (unsigned long)chargeStarts,(unsigned long)dischargeStarts,
        (unsigned long)chargeSeconds,(unsigned long)dischargeSeconds,
        (unsigned long)charged256,minMv,maxMv,(unsigned long)sessions,
        (unsigned long)sessionSeconds,sessionStartPct,sessionEndPct,sessionStartMv,
        sessionMinMv,sessionMaxMv,sessionActive?1:0,(unsigned long)lastSessionSeconds,
        lastSessionStartPct,lastSessionEndPct,lastSessionMinMv,lastSessionMaxMv,
        lastSessionIncomplete?1:0);
    f.flush(); f.close();
    if(n==0 || !statsFs.rename(kTmpPath,kStatsPath)) {
        statsFs.remove(kTmpPath); return false;
    }
    dirty=false; return true;
}

bool GmBatteryStats::observe(int mv,int pct,bool rateKnown,float ratePerHour,uint32_t nowMs)
{
    if(mv<2500 || mv>4500 || pct<0 || pct>100) {
        phase=0; lastValid=false; return false;
    }
    bool changed=false;
    if(!minMv || mv<minMv){minMv=mv;changed=true;}
    if(mv>maxMv){maxMv=mv;changed=true;}
    if(sessionActive) {
        sessionEndPct=pct;
        if(!sessionMinMv || mv<sessionMinMv) sessionMinMv=mv;
        if(mv>sessionMaxMv) sessionMaxMv=mv;
    }
    if(!rateKnown) {
        phase=0; lastValid=false; dirty|=changed; return false;
    }
    const int next=ratePerHour>=kPhaseRate?1:(ratePerHour<=-kPhaseRate?-1:0);
    const bool transition=next!=0 && phase!=next;
    if(transition) {
        if(next==1) {
            if(chargeStarts!=UINT32_MAX) ++chargeStarts;
            if(sessionActive) finishSession(false);
        } else {
            if(dischargeStarts!=UINT32_MAX) ++dischargeStarts;
            if(!sessionActive) {
                sessionActive=true; sessionSeconds=0; sessionStartPct=pct; sessionEndPct=pct;
                sessionStartMv=sessionMinMv=sessionMaxMv=mv;
            }
        }
        changed=true;
    }
    if(lastValid && phase==next && next!=0 && nowMs>lastMs && nowMs-lastMs<=120000) {
        const uint32_t secs=(nowMs-lastMs)/1000;
        uint32_t &total=next==1?chargeSeconds:dischargeSeconds;
        total=satAdd(total,secs);
        if(next==-1 && sessionActive) sessionSeconds=satAdd(sessionSeconds,secs);
        if(next==1 && pct>=lastPct && pct-lastPct<=5) {
            const uint32_t delta=(uint32_t)(pct-lastPct)*256u;
            charged256=satAdd(charged256,delta);
        }
        changed=true;
    }
    lastMs=nowMs; lastPct=pct; lastValid=true; phase=next;
    dirty|=changed;
    return transition;
}

int GmBatteryStats::remainingMinutes(int pct,bool rateKnown,float ratePerHour) const
{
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
