#include "germes_target.h"
// ПТК «Гермес» - профиль платы и метрики интерфейса (см. GermesBoard.h).
#ifdef GERMES_UI

#include "germes/GermesBoard.h"
#include "germes/GermesPanelCtrl.h"
#include "util/ILog.h"
#include <Wire.h>
#include "germes/GermesI2cBus.h"

// Адрес тача для платы 3.5". GT911 выбирает адрес по уровню INT в момент
// сброса, и у разных партий панели он получается разным: 0x14 (наш прежний
// замер) или 0x5D (то, что Elecrow пишет для CrowPanel Advance 3.5"). Гадать
// нельзя - щупаем шину: если на 0x5D кто-то отвечает, берём его.
//
// Важно: этот адрес нужен ДО создания класса панели (LovyanGFX читает его в
// конструкторе), поэтому функция самостоятельная и без состояния: короткий
// скан на своей шине (порт 1, как у тача), результат глобально не кэшируется.
uint8_t germesTouchAddr(void)
{
#if defined(GERMES_PANEL_35)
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
    ILOG_INFO("Germes: тач GT911 - адрес 0x%02X%s", cached,
              found5d ? " (найден на шине)" : " (по умолчанию, 0x5D не ответил)");
    return cached;
#else
    return 0x5D; // у 5"/7" адрес фиксирован и подтверждён вики/схемой
#endif
}

namespace GermesBoard {

Profile profile(void)
{
#if defined(GERMES_PANEL_50)
    return Profile::ADV50;
#elif defined(GERMES_PANEL_35)
    return Profile::ADV35;
#else
    return Profile::ADV70;
#endif
}

bool isRgb(void)
{
    return GERMES_PANEL_RGB != 0;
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
    int16_t w = GermesPanelCtrl::width();
    int16_t h = GermesPanelCtrl::height();
    return uiFor(w, h);
}

void resetCache(void)
{
    cachedW = -1;
    cachedH = -1;
}

bool beginI2C(void)
{
    // Шина планшета: IO15 = SDA, IO16 = SCL (схема V1.5). Делится между
    // GT911 (0x5D), STC8H1K28 (0x30), BM8563 (0x51), MAX17048 (0x36 на J13)
    // и разъёмом J13 наружу. 400 кГц - штатная скорость тача Elecrow.
    //
    // На 3.5" этой шины нет в таком виде: тач GT911 живёт на своём порту
    // I2C (i2c_port=1 в variants/elecrow-adv-35/config.h), а STC/RTC/топливомера
    // на плате не распаяно. Поднимать 15/16 там не только бессмысленно, но и
    // вредно: на 3.5" это другие функции, и захват пинов может помешать
    // панели. Поэтому шина поднимается только для 5"/7".
    if (!GERMES_PANEL_RGB) {
        ILOG_INFO("Germes: I2C периферии планшета не нужна (плата 3.5\")");
        return false;
    }
    if (GermesI2cBus::begin()) {
        ILOG_INFO("Germes: I2C ready (SDA15/SCL16; peripherals 100 kHz, touch 400 kHz)");
        return true;
    }
    ILOG_ERROR("Germes: I2C не поднялась (SDA15/SCL16)");
    return false;
}

} // namespace GermesBoard

#endif // GERMES_UI
