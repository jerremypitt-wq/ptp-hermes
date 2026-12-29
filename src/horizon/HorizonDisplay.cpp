#include "horizon_target.h"
// ПТК «Горизонт» - драйверы панелей CrowPanel Advance 3.5"/5.0"/7.0".
//
// ЕДИНСТВЕННАЯ единица трансляции с LovyanGFX (см. HorizonDisplay.h).
// Хостовый syntax-check её пропускает - она проверяется только сборкой.
//
// Что здесь собрано:
//   1) панель из variants/<плата>/config.h (там же пины и тайминги);
//   2) HorizonLGFXDriver - наследник LGFXDriver: яркость у 5"/7" уходит в
//      STC8H1K28 (у ESP32 пина подсветки там НЕТ), у 3.5" - в Light_PWM;
//      плюс поворот панели для экрана карты (только SPI-панель).
//
// Пины и тайминги сверены по трём источникам:
//   - официальный LovyanGFX_Driver.h Elecrow для 5"/7" (V1.0..V1.5);
//   - стоковый вариант Meshtastic `elecrow_panel` (env elecrow-adv1-43-50-70-tft):
//     радио CS=0, SCK=5, MISO=4, MOSI=6, RESET=19, DIO1=20, BUSY=2;
//   - схема V1.5 (.sch из репозитория Elecrow): J9/J11 идут через ключи
//     CH486F (U9/U11) на IO4/5/6/19/20, канал выбирает DIP S0/S1 («01» =
//     wireless), STC8H1K28 (U13) на IO15/IO16, BM8563 (U4) там же,
//     тач GT911 - 0x5D, усилитель - NS4168 (U10).
//
// Ревизии: у V1.0 подсветка/зуммер были на PCA9557 (0x18)/GPIO, с V1.2 -
// на STC8H1K28 (0x30). Чип определяется в рантайме (HorizonStc), поэтому
// одна сборка работает и на старых, и на новых платах.
//
// Сон экрана: у драйвера device-ui таймаут ВЫКЛЮЧЕН (screenTimeout=0). Он
// гасит экран через Light/blankscreen, а на 5"/7" подсветкой владеет STC -
// штатный путь там даёт «чёрный экран без возврата». Горизонт гасит
// подсветку сам из UI (охранник сна) командой в STC.
//
// ПРОВЕРИТЬ ПО ПРИБОРУ: частота пиксель-клока 14 МГц (у вендора 21 МГц) и
// поведение сна на 5"/7"; жёсткий сброс тача делает STC (TP_RST = P1.7).

#ifdef HORIZON_UI

#include "horizon/HorizonDisplay.h"
#include "horizon/HorizonActivity.h"
#include "horizon/HorizonDisplayRefresh.h"
#include "horizon/HorizonConfig.h"
#include "horizon/HorizonStc.h"
#include "horizon/HorizonBacklight.h"
#include "horizon/HorizonI2cBus.h"
#include "horizon/HorizonWakeGate.h"
#include "horizon/HorizonTouchTap.h"
#include "graphics/driver/LGFXDriver.h"
#include "util/ILog.h"

#include <LovyanGFX.hpp>
#include <Wire.h>

#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include "horizon/HzDisplayTransfer.h"
#endif

#if defined(HORIZON_PANEL_50) && __has_include(<esp_heap_caps.h>)
#include <esp_heap_caps.h>
#define HORIZON_LOG_RGB_WAKE 1
#endif

// Класс панели - единственный источник пинов (variants/*/config.h).
#include "config.h"

// Класс берётся из профиля; имена разные, чтобы в логе сборки и в ошибках
// компилятора сразу было видно, под какую плату компилируется код.
#if defined(HORIZON_PANEL_50)
using HorizonPanel = LGFX_ELECROW_ADV_50;
#elif defined(HORIZON_PANEL_35)
using HorizonPanel = LGFX_ELECROW_ADV_35;
#else
using HorizonPanel = LGFX_ELECROW_ADV_70;
#endif

namespace {

// Профиль панели для логов и «О приборе».
const char *profileTag(void)
{
#if defined(HORIZON_PANEL_35)
    return "Advance 3.5\" (SPI ILI9488)";
#elif defined(HORIZON_PANEL_50)
    return "Advance 5.0\" (RGB)";
#else
    return "Advance 7.0\" (RGB)";
#endif
}

bool gPanelReady = false;
uint8_t gBrightness = 255;
bool gBacklightOn = true;
bool gWakeTap = false;
bool gRefreshPaused = false;
#if HORIZON_PANEL_RGB
enum class Retry : uint8_t { None, Sleep, Wake };
Retry gRetry = Retry::None;
uint8_t gFailures = 0;
uint32_t gNextTry = 0;
#endif

} // namespace

// ===========================================================================
// Драйвер device-ui поверх LGFXDriver<панель>.
// ===========================================================================
class HorizonLGFXDriver : public LGFXDriver<HorizonPanel>
{
  public:
    using LGFXDriver<HorizonPanel>::LGFXDriver;

    void init(DeviceGUI *gui) override
    {
        LGFXDriver<HorizonPanel>::init(gui);
        // Таймаут экрана - наш (охранник сна в UI), а не штатный: на 5"/7"
        // штатный путь гасит панель без участия STC и экран не возвращается.
        LGFXDriver<HorizonPanel>::setScreenTimeout(0);
        if (horizonQuietBacklight()) {
            lv_display_set_flush_cb(this->display, quietFlush);
            ILOG_INFO("Horizon: quiet brightness uses RGB dimming, LED backlight stays at full power");
        }
#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
        lv_display_set_flush_cb(this->display, screenFlush);
#endif
        gPanelReady = true;
        // Подсветку поднять сразу: после сброса STC держит её выключенной.
        horizonPanelSetBrightness(gBrightness ? gBrightness : 200);
        // Перехват чтения тача - ДО LVGL. Штатный драйвер читает только первую
        // точку, и без подмены колбэка касание во сне успевает обновить таймер
        // активности LVGL и нажать кнопку под погашенным экраном.
        if (this->touch) {
            lv_indev_set_user_data(this->touch, this);
            lv_indev_set_read_cb(this->touch, readWakeTouch);
            touchTap.attach(this->touch);
            // Гейт требует повторного опроса после отпускания: на одном IRQ
            // GT911 подтверждение через 40 мс может больше не прийти.
            lv_indev_set_mode(this->touch, LV_INDEV_MODE_TIMER);
            if (lv_timer_t *timer = lv_indev_get_read_timer(this->touch))
                lv_timer_set_period(timer, 20); // 50 Гц и в бывшем IRQ-режиме
        }
    }

    // Яркость. У 3.5" - штатный Light_PWM. У 5"/7" Light нет (подсветкой
    // владеет STC), поэтому базовый метод трогать бессмысленно: сообщаем
    // яркость в STC и запоминаем её для возврата из сна.
    uint8_t getBrightness(void) override { return gBrightness; }

    void setBrightness(uint8_t level) override
    {
        horizonPanelSetBrightness(level);
    }

    // Штатный таймаут отключён - пустая реализация, чтобы device-ui не гасил
    // панель в обход STC.
    void setScreenTimeout(uint16_t timeout) override
    {
        (void)timeout;
        LGFXDriver<HorizonPanel>::setScreenTimeout(0);
    }

#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
    bool trial(HzDisplay35::Mode next)
    {
        auto &stats = hzDisplay35();
        if (stats.boosted() && next == HzDisplay35::Spi) return false;
        if (!transfer.configure(this->display, this->tft, next == HzDisplay35::Dma)) return false;
        lv_display_set_flush_wait_cb(this->display, next == HzDisplay35::Dma ? waitFlush : nullptr);
        if (stats.boosted() != (next == HzDisplay35::Spi)) {
            ISpiLock::Guard bus;
            this->tft->horizonSpiTrial(next == HzDisplay35::Spi);
        }
        stats.select(next, millis());
        if (gBacklightOn) {
            // Restore any pixels affected by the high-speed experiment.
            lv_obj_invalidate(lv_display_get_screen_active(this->display));
            lv_obj_invalidate(lv_display_get_layer_top(this->display));
            lv_obj_invalidate(lv_display_get_layer_sys(this->display));
        }
        return true;
    }

  private:
    HzDisplayTransfer<HorizonPanel> transfer;
    static HorizonLGFXDriver *owner(lv_display_t *disp)
    {
        return static_cast<HorizonLGFXDriver *>(lv_display_get_driver_data(disp));
    }
    static void waitFlush(lv_display_t *disp)
    {
        owner(disp)->transfer.wait();
    }
    static void screenFlush(lv_display_t *disp, const lv_area_t *area, uint8_t *pixels)
    {
        if (hzDisplay35().mode == HzDisplay35::Dma) {
            owner(disp)->transfer.flush(disp, area, pixels);
            return;
        }
        const bool last = lv_display_flush_is_last(disp);
        const uint32_t count = lv_area_get_width(area) * lv_area_get_height(area);
        LGFXDriver<HorizonPanel>::display_flush(disp, area, pixels);
        hzDisplay35().sent(count, millis(), last);
    }

    void changePeriod(lv_indev_t *indev, uint32_t period)
    {
        if (period == touchPeriod) return;
        if (auto *timer = lv_indev_get_read_timer(indev)) {
            lv_timer_set_period(timer, period);
            touchPeriod = period;
        }
    }
    uint32_t touchPeriod = 20;
#endif

  private:
    static void quietFlush(lv_display_t *disp, const lv_area_t *area, uint8_t *pixels)
    {
        const auto format = lv_display_get_color_format(disp);
        if (horizonQuietBacklight() && (format == LV_COLOR_FORMAT_RGB565 || format == LV_COLOR_FORMAT_RGB565_SWAPPED)) {
            // The pinned driver uses packed RGB565 PARTIAL buffers; each area is redrawn
            // before flush. Never dim the persistent framebuffer or a retained DIRECT buffer.
            horizonDimPixels(pixels, size_t(lv_area_get_width(area)) * lv_area_get_height(area),
                            gBrightness, format == LV_COLOR_FORMAT_RGB565_SWAPPED);
        }
        LGFXDriver<HorizonPanel>::display_flush(disp, area, pixels);
    }

    // Своё чтение тача: во сне не отдаём LVGL ни одного касания, а
    // пробуждение - только одиночным коротким тапом (HorizonWakeGate).
    static void readWakeTouch(lv_indev_t *indev, lv_indev_data_t *data)
    {
        auto *self = static_cast<HorizonLGFXDriver *>(lv_indev_get_user_data(indev));
        if (!self) {
            data->state = LV_INDEV_STATE_RELEASED;
            return;
        }
        lgfx::touch_point_t points[5];
        uint8_t count = 0;
        {
            ISpiLock::Guard bus;
            count = self->tft->getTouch(points, 5); // координаты уже с поворотом
        }
        if (horizonPanelAsleep()) {
#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
            self->changePeriod(indev, 20);
#endif
            ++horizonActivity().sleepTouch;
            // Касание во сне до LVGL не доходит: ни одно нажатие не должно
            // обновить его таймер активности (иначе подсветка включится
            // «сама» и первое касание нажмёт кнопку под ним).
            if (!self->wakeSession) {
                self->wakeSession = true;
                self->wakeGate.reset();
            }
            if (self->wakeGate.sample(lv_tick_get(), count, count ? points[0].x : 0,
                                      count ? points[0].y : 0)) {
                gWakeTap = true;
                self->wakeGate.reset(); // another tap may be needed after a bus error
            }
            data->state = LV_INDEV_STATE_RELEASED;
            data->point = self->lastTouch;
            self->touchTap.sample(indev, *data, false);
            return;
        }
        if (self->wakeSession) {
            // Пока рука на стекле после пробуждения, меню не отдаём: ждём,
            // когда отпустят ВСЕ пальцы.
            data->state = LV_INDEV_STATE_RELEASED;
            data->point = self->lastTouch;
            self->touchTap.sample(indev, *data, false);
            if (count == 0) {
                self->wakeSession = false;
                self->wakeGate.reset();
            }
            return;
        }
        data->state = count ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
        if (count)
            self->lastTouch = {(lv_coord_t)points[0].x, (lv_coord_t)points[0].y};
        data->point = self->lastTouch;
        self->touchTap.sample(indev, *data, count == 1);
#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
        auto &stats = hzDisplay35();
        stats.sample(indev, count, millis());
        if (count == 1 && self->touchPeriod == 20 && stats.mode != HzDisplay35::Base) {
            if (auto *timer = lv_display_get_refr_timer(self->display)) lv_timer_ready(timer);
        }
        self->changePeriod(indev, stats.period(count == 1, false));
#endif
    }

    HorizonWakeGate wakeGate;
    HorizonTouchTap touchTap;
    lv_point_t lastTouch = {0, 0};
    bool wakeSession = false;

#if !HORIZON_PANEL_RGB
  public:
    // 3.5" (SPI): экран карты временно уходит в альбом.
    void mapLandscape(bool enabled)
    {
        if (!horizonIsPortrait() || enabled == mapMode)
            return;
        mapMode = enabled;
        {
            ISpiLock::Guard bus; // панель на общей SPI-шине
            this->tft->setRotation(enabled ? 3 : 0);
        }
        lv_display_set_resolution(this->getDisplay(), enabled ? 480 : 320, enabled ? 320 : 480);
    }

  private:
    bool mapMode = false;
#endif
};

namespace {
HorizonLGFXDriver *gDriver = nullptr;
} // namespace

// ===========================================================================
// Публичный интерфейс (HorizonDisplay.h / HorizonPanelCtrl.h)
// ===========================================================================
DisplayDriver *horizonCreateDisplayDriver(uint16_t width, uint16_t height)
{
    ILOG_INFO("Horizon: драйвер панели %s, %ux%u", profileTag(), (unsigned)width, (unsigned)height);
#if HORIZON_PANEL_RGB
    // Ресет-цикл тача ДО создания класса панели: GT911 читает адрес и
    // рабочее состояние в момент инициализации драйвера, и после холодного
    // старта без импульса на GPIO1 + команды 250 он молчит (экран светится,
    // тач мёртвый). Порядок взят из официального урока Elecrow для
    // 4.3/5.0/7.0 (PlatformIO → LVGL_Light_Control, setup()).
    // Шину здесь поднимаем сами: это первое обращение к I2C, до
    // HorizonBoard::beginI2C() в HorizonView::init().
    if (!HorizonI2cBus::begin())
        ILOG_ERROR("Horizon: shared I2C backend init failed");
    HorizonStc &stc = HorizonStc::instance();
    // Ревизию платы можно задать в настройках (stcFamily): автоугадывание
    // по ACK невозможно, а промах семейства читается как «экран не зажёгся».
    stc.setAutoFamily(HorizonConfig::instance().stcFamily);
    stc.begin();               // определить 0x30 и семейство команд
    stc.touchResetCycle();     // 250 + импульс, пока не появится 0x5D
#endif
    gDriver = new HorizonLGFXDriver(width, height);
    return gDriver;
}

int16_t horizonPanelWidth(void)
{
    return HorizonPanel::kNativeW;
}

int16_t horizonPanelHeight(void)
{
    return HorizonPanel::kNativeH;
}

#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
bool horizonDisplayTrial(HzDisplay35::Mode mode)
{
    return gDriver && gPanelReady && gBacklightOn && gDriver->trial(mode);
}
#endif

bool horizonPanelReady(void)
{
    return gPanelReady;
}

void horizonPanelSetBrightness(uint8_t level)
{
    const bool changed = gBrightness != level;
    gBrightness = level;
    if (!gDriver)
        return;
#if HORIZON_PANEL_RGB
    // 5"/7": единственный путь к подсветке - STC8H1K28 по I2C.
    HorizonStc::instance().setBrightness(level);
    if (changed && gPanelReady && gBacklightOn && horizonQuietBacklight()) {
        lv_obj_invalidate(lv_screen_active());
        lv_obj_invalidate(lv_layer_top());
        lv_obj_invalidate(lv_layer_sys());
    }
#else
    (void)changed;
    if (gBacklightOn) gDriver->LGFXDriver<HorizonPanel>::setBrightness(level);
#endif
}

uint8_t horizonPanelBrightness(void)
{
    return gBrightness;
}

// Состояние подсветки - отдельный флаг (gBacklightOn, см. выше), а не
// «яркость больше нуля»: при гашении по таймауту мы НЕ обнуляем выбранную
// пользователем яркость, иначе после пробуждения экран вставал бы на 200
// вместо настроенного значения.
bool horizonPanelWakePending(void)
{
    return gWakeTap;
}

// A tap supersedes any pending OFF retry. After three retries wait for
// explicit user input rather than continuously driving a failed bus.
bool horizonPanelService(uint32_t now, bool timeoutDisabled)
{
    if (!horizonPanelAsleep()) return false;
    if (gWakeTap) {
        gWakeTap = false;
#if HORIZON_PANEL_RGB
        gFailures = 0;
#endif
        return true;
    }
#if HORIZON_PANEL_RGB
    if (timeoutDisabled && gRetry != Retry::Wake) return true;
    if (gRetry == Retry::None || gFailures > 3 || int32_t(now - gNextTry) < 0) return false;
    if (gRetry == Retry::Wake) return true;
    horizonPanelBacklight(false);
    return false;
#else
    (void)now;
    return timeoutDisabled;
#endif
}

void horizonPanelBacklight(bool on)
{
    gWakeTap = false;
    if (on == gBacklightOn && (on || gRefreshPaused)) return;
#if defined(HORIZON_LOG_RGB_WAKE)
    const uint32_t started = millis();
    ILOG_INFO("Horizon RGB backlight %s begin: brightness=%u heap=%lu psram=%lu",
              on ? "wake" : "sleep", unsigned(gBrightness),
              (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
              (unsigned long)heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
#endif
    // Gate input while the result is unknown. Keep rendering the PIN screen
    // if OFF was not confirmed, since the backlight may still be on.
    gBacklightOn = false;
#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
    hzDisplay35().cancel();
    if (gDriver && hzDisplay35().boosted()) gDriver->trial(HzDisplay35::Fast);
#endif
    if (on && gPanelReady) {
        if (gRefreshPaused) horizonDisplayRefresh(lv_display_get_default(), true);
        else lv_refr_now(lv_display_get_default());
        gRefreshPaused = false;
    }
#if HORIZON_PANEL_RGB
    const bool ok = HorizonStc::instance().backlight(on);
#if defined(HORIZON_LOG_RGB_WAKE)
    ILOG_INFO("Horizon RGB backlight %s %s: %lu ms", on ? "wake" : "sleep",
              ok ? "end" : "failed", (unsigned long)(millis() - started));
#endif
    if (!ok) {
        const Retry target = on ? Retry::Wake : Retry::Sleep;
        if (gRetry != target) gFailures = 0;
        gRetry = target;
        if (gFailures < 4) ++gFailures;
        gNextTry = lv_tick_get() + (100u << (2u * (gFailures - 1)));
        return;
    }
    gRetry = Retry::None;
    gFailures = 0;
#else
    if (gDriver)
        gDriver->LGFXDriver<HorizonPanel>::setBrightness(on ? (gBrightness ? gBrightness : 200) : 0);
#endif
    gBacklightOn = on;
    if (!gPanelReady) return;
    if (on) {
        ++horizonActivity().wakes;
        lv_display_trigger_activity(lv_display_get_default());
    } else {
        horizonDisplayRefresh(lv_display_get_default(), false);
        gRefreshPaused = true;
    }
}

bool horizonPanelBacklightOn(void)
{
    return gBacklightOn;
}

bool horizonPanelAsleep(void)
{
    // Спим, только когда драйвер уже создан и подсветку погасили мы сами.
    // До init() флаг ничего не значит (STC ещё не поднят).
    return gPanelReady && !gBacklightOn;
}

void horizonSetMapLandscape(DisplayDriver *d, bool enabled)
{
#if !HORIZON_PANEL_RGB
    if (d && d == gDriver)
        gDriver->mapLandscape(enabled);
#else
    (void)d;
    (void)enabled; // RGB-панели на карте не поворачиваются
#endif
}

#endif // HORIZON_UI
