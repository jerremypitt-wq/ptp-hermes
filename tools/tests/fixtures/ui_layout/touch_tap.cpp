#include "horizon/HorizonTouchTap.h"
#include <cassert>

namespace {
HorizonTouchTap tap;
lv_indev_data_t sample{};
unsigned keyboardOpens = 0;
unsigned actions = 0;

void readTouch(lv_indev_t *indev, lv_indev_data_t *data)
{
    data->point = sample.point;
    data->state = sample.state;
    tap.sample(indev, *data, true);
}

void send(lv_indev_t *indev, int x, int y, bool pressed)
{
    sample.point = {x, y};
    sample.state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    lv_tick_inc(20);
    lv_indev_read(indev);
}

void click(lv_indev_t *indev, lv_obj_t *obj)
{
    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);
    send(indev, coords.x1 + 16, coords.y1 + 16, true);
    send(indev, coords.x1 + 16, coords.y1 + 16, false);
}

void drift(lv_indev_t *indev, lv_obj_t *obj)
{
    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);
    // Both LVGL samples stay within the same widget. The displacement
    // crosses the tap threshold without scrolling this vertical container.
    send(indev, coords.x1 + 16, coords.y1 + 16, true);
    send(indev, coords.x1 + 36, coords.y1 + 16, true);
    send(indev, coords.x1 + 36, coords.y1 + 16, false);
}
}

int main()
{
    lv_init();
    lv_display_create(320, 480);
    auto *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, readTouch);
    tap.attach(indev);

    auto *outer = lv_obj_create(lv_screen_active());
    lv_obj_set_size(outer, 300, 410);
    auto *body = lv_obj_create(outer);
    lv_obj_set_size(body, 270, 320);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    auto *filler = lv_label_create(body);
    lv_obj_set_y(filler, 490);
    lv_label_set_text(filler, "Bottom");
    auto *field = lv_textarea_create(body);
    lv_obj_set_size(field, 200, 36);
    lv_obj_set_y(field, 105);
    lv_obj_add_event_cb(field, [](lv_event_t *) { ++keyboardOpens; }, LV_EVENT_SHORT_CLICKED, nullptr);
    auto *button = lv_button_create(body);
    lv_obj_set_size(button, 100, 34);
    lv_obj_set_y(button, 150);
    lv_obj_add_event_cb(button, [](lv_event_t *) { ++actions; }, LV_EVENT_CLICKED, nullptr);
    auto *toggle = lv_switch_create(body);
    lv_obj_set_size(toggle, 65, 34);
    lv_obj_set_y(toggle, 190);
    auto *options = lv_dropdown_create(body);
    lv_obj_set_y(options, 230);
    lv_obj_update_layout(outer);

    lv_area_t area;
    lv_obj_get_coords(field, &area);
    const int x = area.x1 + 16;
    send(indev, x, area.y1 + 15, true);
    assert(!keyboardOpens);
    send(indev, x, area.y1 + 15, false);
    assert(keyboardOpens == 1);
    drift(indev, field);
    drift(indev, button);
    drift(indev, toggle);
    drift(indev, options);
    assert(keyboardOpens == 1 && actions == 0);
    assert(!lv_obj_has_state(toggle, LV_STATE_CHECKED));
    assert(!lv_dropdown_is_open(options));
    click(indev, button);
    click(indev, toggle);
    click(indev, options);
    assert(actions == 1 && lv_obj_has_state(toggle, LV_STATE_CHECKED));
    assert(lv_dropdown_is_open(options));
    lv_dropdown_close(options);

    // Start the vertical scroll on the field. Pressing again while the
    // throw is active stops the throw without activating the field.
    send(indev, x, area.y1 + 15, true);
    send(indev, x, area.y1 - 2, true);
    send(indev, x, area.y1 - 23, true);
    send(indev, x, area.y1 - 23, false);
    assert(lv_indev_get_scroll_obj(indev) && lv_obj_get_scroll_y(body) > 0);
    assert(keyboardOpens == 1);
    lv_obj_update_layout(outer);
    click(indev, field);
    assert(keyboardOpens == 1);
    // A new gesture is accepted after the previous one has ended.
    lv_obj_update_layout(outer);
    click(indev, field);
    assert(keyboardOpens == 2);

    // Passing over and releasing on the field cannot trigger activation.
    lv_obj_scroll_to_y(body, 0, LV_ANIM_OFF);
    lv_obj_update_layout(outer);
    lv_obj_get_coords(field, &area);
    send(indev, x, area.y1 - 30, true);
    send(indev, x, area.y1 + 10, true);
    send(indev, x, area.y1 + 15, false);
    assert(keyboardOpens == 2);
}
