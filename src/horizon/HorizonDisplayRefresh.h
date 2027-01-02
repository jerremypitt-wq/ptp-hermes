#pragma once

#include <lvgl.h>

// Called on backlight transitions in the LVGL task. Keep the input timer
// alive for WakeGate. LVGL counts invalidation disables, so pair them once.
inline void horizonDisplayRefresh(lv_display_t *display, bool enabled)
{
    if (!display)
        return;
    auto *timer = lv_display_get_refr_timer(display);
    if (!enabled) {
        lv_display_enable_invalidation(display, false);
        if (timer) {
            // Layout changes can resume a paused timer via LV_EVENT_REFR_REQUEST.
            // Park it again without rendering a queued frame.
            lv_timer_set_cb(timer, lv_timer_pause);
            lv_timer_pause(timer);
        }
        return;
    }

    lv_display_enable_invalidation(display, true);
    // Screen (including the PIN lock) and overlays may have changed in sleep.
    lv_obj_invalidate(lv_display_get_screen_active(display));
    lv_obj_invalidate(lv_display_get_layer_top(display));
    lv_obj_invalidate(lv_display_get_layer_sys(display));
    if (timer) {
        lv_timer_set_cb(timer, lv_display_refr_timer);
        lv_timer_resume(timer);
    }
    // Render the current screen (possibly the PIN prompt) before lighting it.
    lv_refr_now(display);
}
