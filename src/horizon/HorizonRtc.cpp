#include "horizon_target.h"
// ПТК «Горизонт» - часы BM8563/PCF8563 (см. HorizonRtc.h).
#ifdef HORIZON_UI

#include "horizon/HorizonRtc.h"
#include "util/ILog.h"
#include "horizon/HorizonI2cBus.h"

namespace {
constexpr uint8_t kAddr = 0x51;
constexpr uint8_t kRegCtrl1 = 0x00;
constexpr uint8_t kRegCtrl2 = 0x01;
constexpr uint8_t kRegSec = 0x02; // 0x02..0x08: сек, мин, час, день, WD, месяц, год
constexpr uint8_t kVL = 0x80;     // bit7 регистра 0x02: напряжение низкое / часы не шли

uint8_t bcd2bin(uint8_t v)
{
    return (uint8_t)((v & 0x0F) + ((v >> 4) * 10));
}
uint8_t bin2bcd(uint8_t v)
{
    return (uint8_t)(((v / 10) << 4) | (v % 10));
}

// Пересчёт дата <-> epoch без timegm (в Arduino-ESP32 timegm есть, но
// зависимость от newlib-нюансов тут ни к чему).
bool toEpoch(int year, int mon, int day, int hour, int min, int sec, uint32_t &out)
{
    if (year < 1970 || year > 2106 || mon < 1 || mon > 12 || day < 1 ||
        hour < 0 || hour > 23 || min < 0 || min > 59 || sec < 0 || sec > 59)
        return false;
    static const uint8_t monthDays[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    const int limit = monthDays[mon - 1] + (mon == 2 && leap ? 1 : 0);
    if (day > limit) return false;
    // days from civil (Howard Hinnant), эпоха 1970-01-01.
    int y = year;
    unsigned m = (unsigned)mon;
    unsigned d = (unsigned)day;
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153u * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = (int64_t)era * 146097 + (int64_t)doe - 719468;
    int64_t total = days * 86400 + hour * 3600 + min * 60 + sec;
    if (total < 0 || total > 0xFFFFFFFFll)
        return false;
    out = (uint32_t)total;
    return true;
}

void fromEpoch(uint32_t epoch, int &year, int &mon, int &day, int &hour, int &min, int &sec)
{
    int64_t z = (int64_t)epoch / 86400 + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = (int64_t)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned d = doy - (153 * mp + 2) / 5 + 1;
    unsigned m = mp + (mp < 10 ? 3 : -9);
    y += (m <= 2);
    year = (int)y;
    mon = (int)m;
    day = (int)d;
    int64_t rem = (int64_t)epoch % 86400;
    hour = (int)(rem / 3600);
    min = (int)((rem % 3600) / 60);
    sec = (int)(rem % 60);
}
} // namespace

HorizonRtc &HorizonRtc::instance(void)
{
    static HorizonRtc rtc;
    return rtc;
}

bool HorizonRtc::readRegs(uint8_t reg, uint8_t *buf, uint8_t len) const
{
    return HorizonI2cBus::readRegister(kAddr, reg, buf, len);
}

bool HorizonRtc::writeRegs(uint8_t reg, const uint8_t *buf, uint8_t len)
{
    if (!buf || !len || len > 16) return false;
    uint8_t bytes[17];
    bytes[0] = reg;
    for (uint8_t i=0;i<len;++i) bytes[i+1]=buf[i];
    return HorizonI2cBus::write(kAddr, bytes, (size_t)len+1);
}

bool HorizonRtc::begin(void)
{
    uint8_t ctrl[2] = {0, 0};
    // Читаем управляющие регистры: ответ = чип на шине.
    if (!readRegs(kRegCtrl1, ctrl, 2)) {
        ILOG_INFO("Horizon: RTC BM8563 нет на 0x%02X (время по millis)", kAddr);
        found = false;
        return false;
    }
    found = true;
    // Нормальный режим: STOP=0, TEST=0, без прерываний.
    ctrl[0] = 0x00;
    ctrl[1] = 0x00;
    if (!writeRegs(kRegCtrl1, ctrl, 2)) {
        ILOG_WARN("Horizon: RTC control write failed; initialization incomplete");
        found = false;
        return false;
    }
    uint8_t sec = 0;
    if (!readRegs(kRegSec, &sec, 1)) {
        ILOG_WARN("Horizon: RTC voltage status read failed");
        found = false;
        return false;
    }
    {
        vl = ((sec & kVL) != 0);
        if (vl)
            ILOG_WARN("Horizon: RTC сообщает VL=1 (время недостоверно после низкого напряжения)");
    }
    ILOG_INFO("Horizon: RTC BM8563 найден (VL=%d)", (int)vl);
    return true;
}

uint32_t HorizonRtc::getEpoch(void) const
{
    if (!found)
        return 0;
    uint8_t r[7] = {0};
    if (!readRegs(kRegSec, r, 7))
        return 0;
    if (r[0] & kVL)
        return 0; // часы не шли - значение недостоверно
    const uint8_t masks[7] = {0x7f,0x7f,0x3f,0x3f,0x07,0x1f,0xff};
    for (unsigned i = 0; i < 7; ++i) {
        if (i == 4) continue;
        const uint8_t v = r[i] & masks[i];
        if ((v & 0x0f) > 9 || (v >> 4) > 9) return 0;
    }
    int sec = bcd2bin(r[0] & 0x7F);
    int min = bcd2bin(r[1] & 0x7F);
    int hour = bcd2bin(r[2] & 0x3F);
    int day = bcd2bin(r[3] & 0x3F);
    int mon = bcd2bin(r[5] & 0x1F);
    // BM8563: год 0..99 = 2000..2099. Для 2024-2036 (окно синхронизации) ок.
    int year = 2000 + bcd2bin(r[6]);
    uint32_t out = 0;
    if (!toEpoch(year, mon, day, hour, min, sec, out))
        return 0;
    return out;
}

bool HorizonRtc::setEpoch(uint32_t epoch)
{
    if (!found || epoch == 0)
        return false;
    int y, mo, d, h, mi, s;
    fromEpoch(epoch, y, mo, d, h, mi, s);
    if (y < 2000 || y > 2099)
        return false;
    // День недели чипу не нужен (в прошивке не используется), пишем 1 = Пн.
    uint8_t r[7];
    r[0] = bin2bcd((uint8_t)s) & 0x7F; // VL сбрасывается записью
    r[1] = bin2bcd((uint8_t)mi);
    r[2] = bin2bcd((uint8_t)h);
    r[3] = bin2bcd((uint8_t)d);
    r[4] = 1;
    r[5] = bin2bcd((uint8_t)mo);
    r[6] = bin2bcd((uint8_t)(y - 2000));
    if (!writeRegs(kRegSec, r, 7))
        return false;
    vl = false;
    lastWritten = epoch;
    return true;
}

void HorizonRtc::tick(uint32_t nowMs, uint32_t epoch, uint32_t periodMs)
{
    if (!found || epoch == 0)
        return;
    if (lastWritten != 0 && epoch == lastWritten)
        return; // ничего не изменилось
    if (lastWriteMs != 0 && (uint32_t)(nowMs - lastWriteMs) < periodMs)
        return;
    lastWriteMs = nowMs;
    if (setEpoch(epoch)) {
        lastWriteMs = nowMs;
    }
}

#endif // HORIZON_UI
