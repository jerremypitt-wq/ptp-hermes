#include "germes_target.h"
// ПТП «Гермес» - профиль платы и метрики интерфейса (см. GermesBoard.h).
#ifdef GERMES_UI

#include "germes/GermesBoard.h"
#include "germes/GermesPanelCtrl.h"
#include "util/ILog.h"
#include <Wire.h>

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
        m.statusH = 30;
        m.headerH = 56;
        m.footerH = 26;
        m.inputH = 64;
        m.rowH = 56;
        m.buttonH = 48;
        m.backW = 84;
        m.pad = 12;
        m.gap = 8;
        m.radius = 6;
        m.menuCols = 4;
        m.menuRows = 2;
        m.keyH = 52;
        m.kbdH = 240;
        m.twoPane = (w > h);      // альбом: список слева, содержимое справа
        m.paneSplit = (int16_t)(w * 34 / 100);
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
    if (Wire.begin(15, 16, 400000)) {
        ILOG_INFO("Germes: I2C поднята (SDA15/SCL16, 400 кГц)");
        return true;
    }
    ILOG_ERROR("Germes: I2C не поднялась (SDA15/SCL16)");
    return false;
}

} // namespace GermesBoard

#endif // GERMES_UI
