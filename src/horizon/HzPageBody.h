#pragma once

// The clip rectangle starts below the status bar. Existing builders use
// screen-relative coordinates, so keep their content origin at (0, 0).
// LVGL can now size a new child before positioning it without invalidating
// the header at its temporary y=0. Never suppress other LVGL invalidations.
inline lv_obj_t *hzMakePageBody(lv_obj_t *root, int32_t top, int32_t height)
{
    auto *body = lv_obj_create(root);
    lv_obj_remove_style_all(body);
    lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(body, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(body, 0, top);
    lv_obj_set_size(body, lv_pct(100), height - top);
    lv_obj_set_style_pad_top(body, -top, LV_PART_MAIN);
    return body;
}
