#pragma once

// The compact status labels are direct children of the first child, unlike
// the RGB layout. Call only for the explicit list of compatible screens.
inline bool hzKeepStatus(lv_obj_t *root, lv_obj_t *timeLabel)
{
    if (!root || !timeLabel || root != lv_screen_active() ||
        lv_obj_get_scroll_y(root) || lv_obj_get_scroll_x(root) || !lv_obj_get_child_count(root))
        return false;
    auto *bar = lv_obj_get_parent(timeLabel);
    if (!bar || lv_obj_get_child(root, 0) != bar) return false;
    // Keep the bar in place. Deleting from the end also avoids repeatedly
    // moving the child array when the screen contains many controls.
    for (auto n = lv_obj_get_child_count(root); n > 1; --n)
        lv_obj_delete(lv_obj_get_child(root, n - 1));
    return true;
}
