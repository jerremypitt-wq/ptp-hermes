#include "horizon_target.h"
// ПТК «Горизонт» - профиль платы и метрики интерфейса (см. HorizonBoard.h).
#ifdef HORIZON_UI

#include "horizon/HorizonBoard.h"
#include "horizon/HorizonPanelCtrl.h"
#include "util/ILog.h"
#include <Wire.h>
#include "horizon/HorizonI2cBus.h"

// Адрес тача для платы 3.5". GT911 выбирает адрес по уровню INT в момент
// сброса, и у разных партий панели он получается разным: 0x14 (наш прежний
// замер) или 0x5D (то, что Elecrow пишет для CrowPanel Advance 3.5"). Гадать
// нельзя - щупаем шину: если на 0x5D кто-то отвечает, берём его.
//
// Важно: этот адрес нужен ДО создания класса панели (LovyanGFX читает его в
// конструкторе), поэтому функция самостоятельная и без состояния: короткий
// скан на своей шине (порт 1, как у тача), результат глобально не кэшируется.
uint8_t horizonTouchAddr(void)
{
#if defined(HORIZON_PANEL_35)
    // Своя шина тача: порт 1, SDA15/SCL16 (см. variants/elecrow-adv-35).
    static uint8_t cached = 0;
    if (cached)
        return cached;
    TwoWire &bus = Wire1;
    bus.begin(15, 16, 400000);
    bool found5d = false;
    bus.beginTransmission(0x5D);
    found5d = bus.endTransmission() == 0;
    bus.end();
    cached = found5d ? 0x5D : 0x14; // 0x14 - проверенный в поле вариант
    ILOG_INFO("Horizon: тач GT911 - адрес 0x%02X%s", cached,
              found5d ? " (найден на шине)" : " (по умолчанию, 0x5D не ответил)");
    return cached;
#else
    return 0x5D; // у 5"/7" адрес фиксирован и подтверждён вики/схемой
#endif
}

namespace HorizonBoard {

Profile profile(void)
{
#if defined(HORIZON_PANEL_50)
    return Profile::ADV50;
#elif defined(HORIZON_PANEL_35)
    return Profile::ADV35;
#else
    return Profile::ADV70;
#endif
}

bool isRgb(void)
{
    return HORIZON_PANEL_RGB != 0;
}

int16_t nativeWidth(void)
{
    return isRgb() ? 800 : 480;
}

int16_t nativeHeight(void)
{
    return isRgb() ? 480 : 320;
}

const char *profileName(void)
{
    switch (profile()) {
    case Profile::ADV35:
        return "CrowPanel Advance 3.5\"";
    case Profile::ADV50:
        return "CrowPanel Advance 5.0\"";
    default:
        return "CrowPanel Advance 7.0\"";
    }
}

namespace {

Metrics metricsFor(int16_t w, int16_t h)
{
    Metrics m{};
    const bool big = (w >= 700 || h >= 700); // 800x480 в любой ориентации
    const int16_t minSide = (w < h) ? w : h;

    if (big) {
        // Планшет: крупные строки и кнопки под палец в перчатке.
        m.statusH = 26;
        m.headerH = 48;
        m.footerH = 26;
        m.inputH = 52;
        m.rowH = 48;
        m.buttonH = 42;
        m.backW = 64;
        m.pad = 10;
        m.gap = 6;
        m.radius = 6;
        m.menuCols = 4;
        m.menuRows = 2;
        m.keyH = 42;
        m.kbdH = 200;
        m.twoPane = (w > h);      // альбом: список слева, содержимое справа
        m.paneSplit = (int16_t)(w * 30 / 100);
        m.menuGlyph = true;
        m.compact = false;
    } else {
        // 480x320 и 320x480: прежние метрики исходного прибора (проверено в поле).
        m.statusH = 22;
        m.headerH = 40;
        m.footerH = 20;
        m.inputH = 48;
        m.rowH = 38;
        m.buttonH = 34;
        m.backW = 64;
        m.pad = 6;
        m.gap = 4;
        m.radius = 4;
        m.menuCols = (w > h) ? 4 : 2;
        m.menuRows = (w > h) ? 2 : 4;
        m.keyH = 34;
        m.kbdH = 150;
        m.twoPane = false;
        m.paneSplit = 0;
        m.menuGlyph = true;
        m.compact = true;
    }
    (void)minSide;
    return m;
}

Metrics cached{};
int16_t cachedW = -1;
int16_t cachedH = -1;

} // namespace

const Metrics &uiFor(int16_t w, int16_t h)
{
    if (w != cachedW || h != cachedH) {
        cached = metricsFor(w, h);
        cachedW = w;
        cachedH = h;
    }
    return cached;
}

const Metrics &ui(void)
{
    // Размер берём у панели, а не у LVGL: до создания дисплея метрики уже
    // нужны (заставка строится сразу), а gfx.init() случается позже.
    int16_t w = HorizonPanelCtrl::width();
    int16_t h = HorizonPanelCtrl::height();
    return uiFor(w, h);
}

void resetCache(void)
{
    cachedW = -1;
    cachedH = -1;
}

bool beginI2C(void)
{
    // На всех Advance 3.5/5/7 RTC BM8563 подключён к SDA15/SCL16 (0x51).
    // 3.5" использует LGFX I2C port 1, тот же порт, что и GT911; 5"/7"
    // используют port 0. HorizonI2cBus::begin() повторно использует уже
    // поднятую touch-шину, если пины совпадают.

    if (HorizonI2cBus::begin()) {
        ILOG_INFO("Horizon: I2C ready (SDA15/SCL16; RTC 100 kHz)");
        return true;
    }
    ILOG_ERROR("Horizon: I2C не поднялась (SDA15/SCL16)");
    return false;
}

} // namespace HorizonBoard

#endif // HORIZON_UI
