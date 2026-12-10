#pragma once

#include "lvgl.h"
#include <initializer_list>

// Keep LVGL's normal press, scroll and drag handling. Only suppress actions
// dispatched on tap when the touch was actually a drag or stopped a throw.
class HorizonTouchTap {
public:
    void attach(lv_indev_t *indev)
    {
        lv_indev_set_scroll_limit(indev, kMovementLimit);
        for (auto event : {LV_EVENT_SHORT_CLICKED, LV_EVENT_CLICKED, LV_EVENT_RELEASED,
                           LV_EVENT_LONG_PRESSED, LV_EVENT_LONG_PRESSED_REPEAT})
            lv_indev_add_event_cb(indev, filter, event, this);
    }

    void sample(lv_indev_t *indev, const lv_indev_data_t &data, bool singleTouch)
    {
        if (data.state == LV_INDEV_STATE_RELEASED) {
            down_ = false;
            return;
        }
        if (!down_) {
            down_ = true;
            origin_ = data.point;
            cancelled_ = lv_indev_get_scroll_obj(indev) != nullptr;
        }
        const auto dx = data.point.x - origin_.x;
        const auto dy = data.point.y - origin_.y;
        if (!singleTouch || dx > kMovementLimit || dx < -kMovementLimit ||
            dy > kMovementLimit || dy < -kMovementLimit)
            cancelled_ = true;
    }

private:
    static constexpr int kMovementLimit = 10;

    static bool activatesOnRelease(lv_obj_t *obj)
    {
        if (!obj) return false;
        if (lv_obj_has_flag(obj, LV_OBJ_FLAG_CHECKABLE)) return true;
#if LV_USE_DROPDOWN
        if (lv_obj_check_type(obj, &lv_dropdown_class) ||
            lv_obj_check_type(obj, &lv_dropdownlist_class)) return true;
#endif
#if LV_USE_TABLE
        if (lv_obj_check_type(obj, &lv_table_class)) return true;
#endif
        return false;
    }

    static void filter(lv_event_t *event)
    {
        auto *tap = static_cast<HorizonTouchTap *>(lv_event_get_user_data(event));
        if (!tap->cancelled_) return;
        auto *indev = static_cast<lv_indev_t *>(lv_event_get_target(event));
        if (lv_event_get_code(event) == LV_EVENT_RELEASED) {
            auto *obj = static_cast<lv_obj_t *>(lv_event_get_param(event));
            if (!activatesOnRelease(obj) || lv_indev_get_scroll_obj(indev)) return;
            // LVGL clears the pressed style on press-lost without selecting
            // a dropdown option or a table cell.
            lv_obj_send_event(obj, LV_EVENT_PRESS_LOST, indev);
        }
        lv_indev_stop_processing(indev);
    }

    lv_point_t origin_{};
    bool down_ = false;
    bool cancelled_ = false;
};
