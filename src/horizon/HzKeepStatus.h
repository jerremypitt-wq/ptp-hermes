#pragma once

// The compact status labels are direct children of the first child, unlike
// the RGB layout. Call only for the explicit list of compatible screens.
inline bool hzKeepStatus(lv_obj_t *root, lv_obj_t *timeLabel, lv_obj_t *body)
{
    if (!root || !timeLabel || !body || root != lv_screen_active() ||
        lv_obj_get_scroll_y(root) || lv_obj_get_scroll_x(root) || lv_obj_get_child_count(root) < 2)
        return false;
    auto *bar = lv_obj_get_parent(timeLabel);
    if (!bar || lv_obj_get_child(root, 0) != bar || lv_obj_get_child(root, 1) != body) return false;
    // Remove transient siblings such as a keyboard, then invalidate the
    // whole body once. The retained parent clips every newly created child.
    for (auto n = lv_obj_get_child_count(root); n > 2; --n)
        lv_obj_delete(lv_obj_get_child(root, n - 1));
    lv_obj_clean(body);
    return true;
}
