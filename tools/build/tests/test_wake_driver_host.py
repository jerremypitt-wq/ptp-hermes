"""Exercise the real panel driver and STC against host LVGL/LGFX/Wire doubles.

This verifies the input/backlight contract; it is not a firmware or device test.
"""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
CONFIG = r'''#pragma once
#include <cstdint>
namespace lgfx { struct touch_point_t { int x = 40, y = 70, id = 0, size = 0; }; }
bool horizonIsPortrait();
struct FakePanel {
    static constexpr int16_t kNativeW = 800, kNativeH = 480;
    uint8_t count = 0;
    lgfx::touch_point_t points[5];
    uint8_t getTouch(lgfx::touch_point_t *out, uint8_t max) {
        uint8_t n = count < max ? count : max;
        for (uint8_t i = 0; i < n; ++i) out[i] = points[i];
        return n;
    }
    void setRotation(int) {}
};
using LGFX_ELECROW_ADV_35 = FakePanel;
using LGFX_ELECROW_ADV_50 = FakePanel;
using LGFX_ELECROW_ADV_70 = FakePanel;
'''
DRIVER = r'''#pragma once
#include <cstdint>
#include "config.h"
using lv_coord_t = int;
struct lv_point_t { int x, y; };
struct lv_display_t {};
struct lv_area_t { int x1,y1,x2,y2; };
inline int lv_area_get_width(const lv_area_t *a){return a->x2-a->x1+1;}
inline int lv_area_get_height(const lv_area_t *a){return a->y2-a->y1+1;}
constexpr int LV_COLOR_FORMAT_RGB565=1,LV_COLOR_FORMAT_RGB565_SWAPPED=2;
inline int lv_display_get_color_format(lv_display_t*){return LV_COLOR_FORMAT_RGB565_SWAPPED;}
inline void (*flush_callback)(lv_display_t*,const lv_area_t*,uint8_t*)=nullptr;
inline int invalidations=0,flushes=0;
inline void lv_display_set_flush_cb(lv_display_t*,decltype(flush_callback) cb){flush_callback=cb;}
inline void* lv_screen_active(){return nullptr;}
inline void* lv_layer_top(){return nullptr;}
inline void* lv_layer_sys(){return nullptr;}
inline void lv_obj_invalidate(void*){++invalidations;}
struct lv_indev_t {};
struct lv_timer_t {};
inline lv_display_t *lv_display_get_default() { static lv_display_t d; return &d; }
inline lv_timer_t refreshTimer;
inline bool paused=false;
inline int enabled=1, redraws=0;
inline lv_timer_t *lv_display_get_refr_timer(lv_display_t*) { return &refreshTimer; }
inline void lv_display_enable_invalidation(lv_display_t*,bool on) { enabled+=on ? 1 : -1; }
inline void lv_timer_pause(lv_timer_t*) { paused=true; }
inline void lv_timer_resume(lv_timer_t*) { paused=false; }
inline void lv_display_refr_timer(lv_timer_t*) { ++redraws; }
inline void (*refreshCallback)(lv_timer_t*)=lv_display_refr_timer;
inline void lv_timer_set_cb(lv_timer_t*,decltype(refreshCallback) callback) { refreshCallback=callback; }
inline void *lv_display_get_screen_active(lv_display_t*) { return lv_screen_active(); }
inline void *lv_display_get_layer_top(lv_display_t*) { return lv_layer_top(); }
inline void *lv_display_get_layer_sys(lv_display_t*) { return lv_layer_sys(); }
void lv_refr_now(lv_display_t*);
struct lv_obj_t {};
struct lv_event_t {};
enum lv_event_code_t {
    LV_EVENT_SHORT_CLICKED, LV_EVENT_CLICKED, LV_EVENT_RELEASED,
    LV_EVENT_LONG_PRESSED, LV_EVENT_LONG_PRESSED_REPEAT, LV_EVENT_PRESS_LOST,
};
constexpr unsigned LV_OBJ_FLAG_CHECKABLE = 1;
inline bool lv_obj_has_flag(lv_obj_t *, unsigned) { return false; }
inline void lv_indev_set_scroll_limit(lv_indev_t *, uint8_t) {}
inline void lv_indev_add_event_cb(lv_indev_t *, void (*)(lv_event_t *), lv_event_code_t, void *) {}
inline lv_obj_t *lv_indev_get_scroll_obj(lv_indev_t *) { return nullptr; }
inline void *lv_event_get_user_data(lv_event_t *) { return nullptr; }
inline void *lv_event_get_target(lv_event_t *) { return nullptr; }
inline void *lv_event_get_param(lv_event_t *) { return nullptr; }
inline lv_event_code_t lv_event_get_code(lv_event_t *) { return LV_EVENT_CLICKED; }
inline void lv_obj_send_event(lv_obj_t *, lv_event_code_t, void *) {}
inline void lv_indev_stop_processing(lv_indev_t *) {}
struct lv_indev_data_t { int state = 0; lv_point_t point = {0, 0}; };
constexpr int LV_INDEV_STATE_RELEASED = 0, LV_INDEV_STATE_PRESSED = 1;
constexpr int LV_INDEV_MODE_TIMER = 0, LV_INDEV_MODE_EVENT = 1;
using read_cb_t = void (*)(lv_indev_t *, lv_indev_data_t *);
extern int indev_mode;
extern read_cb_t read_callback;
extern void *read_user_data;
extern uint32_t tick_now, inactive_ms;
extern int activity_count, physical_level, timer_period;
inline lv_timer_t *lv_indev_get_read_timer(lv_indev_t *) { static lv_timer_t timer; return &timer; }
inline void lv_timer_set_period(lv_timer_t *, uint32_t period) { timer_period = static_cast<int>(period); }
inline void lv_indev_set_user_data(lv_indev_t *, void *data) { read_user_data = data; }
inline void *lv_indev_get_user_data(lv_indev_t *) { return read_user_data; }
inline void lv_indev_set_read_cb(lv_indev_t *, read_cb_t cb) { read_callback = cb; }
inline void lv_indev_set_mode(lv_indev_t *, int mode) { indev_mode = mode; }
inline uint32_t lv_tick_get() { return tick_now; }
inline void lv_display_trigger_activity(lv_display_t *) { inactive_ms = 0; ++activity_count; }
inline void lv_display_set_resolution(lv_display_t *, int, int) {}
struct ISpiLock { struct Guard { Guard() {} }; };
struct DeviceGUI {};
class DisplayDriver {
protected:
    lv_indev_t *touch = nullptr;
    lv_display_t* display = getDisplay();
public:
    virtual ~DisplayDriver() = default;
    virtual void init(DeviceGUI *) { static lv_indev_t indev; touch = &indev; }
    virtual uint8_t getBrightness() {return 255;}
    virtual void setBrightness(uint8_t) {}
    virtual void setScreenTimeout(uint16_t) {}
    lv_display_t *getDisplay() { return lv_display_get_default(); }
};
template<class T> class LGFXDriver : public DisplayDriver {
protected:
    T *tft = new T;
    static void display_flush(lv_display_t*,const lv_area_t*,uint8_t*){++flushes;}
public:
    LGFXDriver(uint16_t, uint16_t) {}
    void init(DeviceGUI *gui) override { DisplayDriver::init(gui); }
    void setBrightness(uint8_t level) override { physical_level = level; }
    void setScreenTimeout(uint16_t) override {}
    T *panel() { return tft; }
};
'''
ARDUINO = r'''#pragma once
#include <cstdint>
constexpr int OUTPUT = 1, INPUT = 0, LOW = 0;
inline void pinMode(int, int) {}
inline void digitalWrite(int, int) {}
inline void delay(int) {}
inline uint32_t millis() { return 0; }
'''
WIRE = r'''#pragma once
#include <cstdint>
#include <vector>
struct FakeWire {
    std::vector<uint8_t> commands;
    void begin(int, int, int) {}
    void end() {}
    void beginTransmission(uint8_t) {}
    void write(uint8_t v) { commands.push_back(v); }
    int endTransmission() { return 0; }
};
extern FakeWire Wire;
'''
HARNESS = r'''#include "graphics/driver/LGFXDriver.h"
#include "Wire.h"
#include "horizon/HorizonConfig.h"
#include "horizon/HorizonDisplay.h"
#include "horizon/HorizonActivity.h"
#include "horizon/HorizonStc.h"
#include "horizon/HorizonBacklight.h"
#include <cassert>
int indev_mode = LV_INDEV_MODE_EVENT;
read_cb_t read_callback = nullptr;
void *read_user_data = nullptr;
uint32_t tick_now = 0, inactive_ms = 0;
int activity_count = 0, physical_level = -1, timer_period = 0;
bool rejectWrite=false, confirmedOff=false;
FakeWire Wire;
void lv_refr_now(lv_display_t *display) {
    assert(display == lv_display_get_default() && !paused && enabled==1);
    assert(refreshCallback==lv_display_refr_timer && horizonPanelAsleep());
#if HORIZON_PANEL_RGB
    // When OFF lost its ACK the LED state may be unknown.
    assert(confirmedOff || Wire.commands.back()==245);
#else
    assert(physical_level==0);
#endif
    refreshCallback(&refreshTimer);
}
namespace HorizonI2cBus {
bool begin(){return true;}
bool probe(uint8_t){return true;}
bool write(uint8_t,const uint8_t *data,size_t size){
    for(size_t i=0;i<size;++i)Wire.commands.push_back(data[i]);
    if (!rejectWrite && size && data[0]<=245) confirmedOff=(data[0]==245);
    return !rejectWrite;
}
}
bool horizonIsPortrait() { return false; }
HorizonConfig &HorizonConfig::instance() { static HorizonConfig cfg; return cfg; }

int main() {
    DeviceGUI gui;
    auto *driver = static_cast<LGFXDriver<FakePanel> *>(horizonCreateDisplayDriver(800, 480));
    driver->init(&gui);
    // Polling after release is necessary even when the base driver used IRQ mode.
    assert(read_callback && indev_mode == LV_INDEV_MODE_TIMER && timer_period == 20);
    lv_indev_t touch;
    lv_indev_data_t data;
    auto read = [&](uint32_t now, uint8_t fingers) {
        tick_now = now;
        driver->panel()->count = fingers;
        read_callback(&touch, &data);
    };
    read(1, 1);
    assert(data.state == LV_INDEV_STATE_PRESSED && data.point.x == 40 && data.point.y == 70);
    read(5, 0);
    assert(data.state == LV_INDEV_STATE_RELEASED);
    horizonPanelSetBrightness(133);
#if defined(HORIZON_PANEL_50)
    assert(flush_callback && driver->getBrightness()==133);
    uint8_t pixels[2]={255,255};lv_area_t area={0,0,0,0};
    flush_callback(driver->getDisplay(),&area,pixels);
    assert(((pixels[0]<<8)|pixels[1])==horizonDim565(65535,133));
    assert(flushes==1 && invalidations>=3);
#else
    assert(!flush_callback);
#endif
    horizonPanelBacklight(false);
    assert(horizonPanelAsleep() && !horizonPanelBacklightOn() && horizonPanelBrightness() == 133);
#if HORIZON_PANEL_RGB
    assert(Wire.commands.back() == 245 && HorizonStc::instance().brightness() == 133);
#else
    assert(physical_level == 0);
#endif
    horizonPanelBacklight(false); // idempotent, do not double-disable invalidation
    assert(paused && !enabled && !redraws);
    lv_timer_resume(&refreshTimer); // a layout event may resume it
    refreshCallback(&refreshTimer);
    assert(paused && !redraws);
    const auto initial = horizonActivity();
    // A grip never reaches LVGL and cannot reset inactivity.
    read(100, 2); assert(data.state == LV_INDEV_STATE_RELEASED);
    read(130, 1); assert(data.state == LV_INDEV_STATE_RELEASED);
    read(160, 0); assert(data.state == LV_INDEV_STATE_RELEASED);
    read(500, 0); assert(activity_count == 0 && horizonPanelAsleep());
    // Brief solitary tap: wait for stable release and wake without a click.
    read(520, 1); assert(data.state == LV_INDEV_STATE_RELEASED);
    read(585, 0); assert(data.state == LV_INDEV_STATE_RELEASED && activity_count == 0);
    inactive_ms=60000;
    read(630, 0);
    // A tap may only queue wake. Preserve the original inactivity for the PIN check.
    assert(horizonPanelAsleep() && !activity_count && !redraws && inactive_ms==60000);
    assert(horizonPanelWakePending() && horizonPanelService(tick_now, false));
    horizonPanelBacklight(true);
    assert(!horizonPanelWakePending() && !inactive_ms);
    assert(horizonActivity().sleepTouch-initial.sleepTouch==7 && horizonActivity().wakes-initial.wakes==1);
    assert(!horizonPanelAsleep() && horizonPanelBacklightOn() && activity_count == 1);
    assert(data.state == LV_INDEV_STATE_RELEASED && horizonPanelBrightness() == 133);
#if HORIZON_PANEL_RGB
    assert(Wire.commands.back() == (horizonQuietBacklight() ? 0 : (255 - 133) * 244 / 255));
    assert(HorizonStc::instance().brightness() == 133);
#else
    assert(physical_level == 133);
#endif
    assert(redraws==1 && enabled==1 && !paused);
    read(650, 1); assert(data.state == LV_INDEV_STATE_RELEASED);
    read(680, 0); assert(data.state == LV_INDEV_STATE_RELEASED);
    read(710, 1); assert(data.state == LV_INDEV_STATE_PRESSED);
    read(720, 0);
    // If something else turns on the backlight mid-touch, the hand is still
    // blocked until it has been fully released.
    horizonPanelBacklight(false);
    read(800, 1);
    horizonPanelBacklight(true);
    assert(redraws==2 && enabled==1 && !paused);
    read(850, 1); assert(data.state == LV_INDEV_STATE_RELEASED);
    read(870, 0); assert(data.state == LV_INDEV_STATE_RELEASED);
    read(900, 1); assert(data.state == LV_INDEV_STATE_PRESSED);
    read(920, 0);
    horizonPanelBacklight(false);
    const auto savedWrites=Wire.commands.size();
    horizonPanelSetBrightness(90);
    driver->setBrightness(100);
    assert(horizonPanelAsleep() && horizonPanelBrightness()==100);
    assert(Wire.commands.size()==savedWrites);
#if !HORIZON_PANEL_RGB
    assert(!physical_level);
    horizonPanelBacklight(true);
    assert(physical_level==100);
#else
    horizonPanelBacklight(true);
    assert(HorizonStc::instance().brightness()==100);
    // Lost OFF acknowledgement: keep the PIN drawable. Retry across clock wrap.
    tick_now=UINT32_MAX-100;
    rejectWrite=true;
    horizonPanelBacklight(false);
    assert(horizonPanelAsleep() && !paused && enabled==1);
    const auto atFailure=Wire.commands.size();
    for(unsigned n=0;n<100;n++) assert(!horizonPanelService(tick_now+n,false));
    assert(Wire.commands.size()==atFailure);
    rejectWrite=false;
    tick_now+=200;
    assert(!horizonPanelService(tick_now,false));
    assert(Wire.commands.size()==atFailure+1 && Wire.commands.back()==245);
    assert(paused && !enabled);
    // A failed ON must not let blind touches activate widgets.
    rejectWrite=true;
    int previousActivity=activity_count;
    horizonPanelBacklight(true);
    assert(horizonPanelAsleep() && activity_count==previousActivity && confirmedOff);
    read(140,1); assert(data.state==LV_INDEV_STATE_RELEASED);
    read(150,0);
    rejectWrite=false;
    tick_now=350;
    assert(horizonPanelService(tick_now,false));
    horizonPanelBacklight(true);
    assert(!horizonPanelAsleep() && !paused && enabled==1);
    assert(activity_count==previousActivity+1);
    // Persistent fault: one attempt plus three retries, no hot loop.
    rejectWrite=true;
    const auto fault=Wire.commands.size();
    horizonPanelBacklight(false);
    for(int i=0;i<200;i++) {tick_now+=200;assert(!horizonPanelService(tick_now,false));}
    assert(Wire.commands.size()==fault+4);
    // OFF may have reached the LEDs despite a missing ACK. Force ON.
    rejectWrite=false;
    assert(horizonPanelService(tick_now,true));
    horizonPanelBacklight(true);
    assert(Wire.commands.size()==fault+5 && !horizonPanelAsleep());
#endif
}
'''


class WakeDriverHost(unittest.TestCase):
    def test_panel_driver_sleep_and_backlight(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ is not installed")
        with tempfile.TemporaryDirectory(prefix="gm-wake-driver-") as directory:
            tmp = Path(directory)
            (tmp / "graphics/driver").mkdir(parents=True)
            (tmp / "graphics/driver/LGFXDriver.h").write_text(DRIVER, encoding="utf-8")
            (tmp / "lvgl.h").write_text('#pragma once\n#include "graphics/driver/LGFXDriver.h"\n', encoding="utf-8")
            (tmp / "config.h").write_text(CONFIG, encoding="utf-8")
            (tmp / "Arduino.h").write_text(ARDUINO, encoding="utf-8")
            (tmp / "Wire.h").write_text(WIRE, encoding="utf-8")
            (tmp / "LovyanGFX.hpp").write_text("#pragma once\n", encoding="utf-8")
            (tmp / "main.cpp").write_text(HARNESS, encoding="utf-8")
            (tmp / "util").mkdir()
            (tmp / "util/ILog.h").write_text(
                "#pragma once\n#define ILOG_INFO(...) ((void)0)\n#define ILOG_ERROR(...) ((void)0)\n#define ILOG_WARN(...) ((void)0)\n",
                encoding="utf-8",
            )
            for panel in ("35", "50", "70"):
                with self.subTest(panel=panel):
                    binary = tmp / ("wake-" + panel)
                    result = subprocess.run(
                        [cxx, "-std=c++17", "-DARCH_ESP32", "-DHORIZON_PANEL_" + panel,
                         "-I", str(tmp), "-I", str(ROOT / "src"),
                         str(ROOT / "src/horizon/HorizonDisplay.cpp"),
                         str(ROOT / "src/horizon/HorizonStc.cpp"), str(tmp / "main.cpp"),
                         "-o", str(binary)], capture_output=True, text=True,
                    )
                    self.assertEqual(result.returncode, 0, result.stderr)
                    run = subprocess.run([str(binary)], capture_output=True, text=True)
                    self.assertEqual(run.returncode, 0, run.stderr)

    def test_screen_rebuild_does_not_wake_sleeping_panel(self):
        src = (ROOT / "src/horizon/HorizonUI.cpp").read_text(encoding="utf-8")
        clear = src.split("void HorizonUI::clearScreen(Screen s)", 1)[1].split(
            "lv_obj_t *HorizonUI::addStatusBar", 1)[0]
        self.assertNotIn("hideSleepGuard()", clear)


if __name__ == "__main__":
    unittest.main()
