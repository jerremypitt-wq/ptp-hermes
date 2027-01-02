#include "horizon/HorizonTouchTap.h"
#include <cassert>

#include "horizon/HorizonDisplayRefresh.h"

#include "horizon/HzKeepStatus.h"
#include "horizon/HzPageBody.h"
#include "horizon/HzDisplay35.h"
#include <cstdio>
#include <cstring>

namespace {
uint32_t areaPixels;
uint16_t panelImage[480 * 320], retainedImage[480 * 320];
void statusTransition(int width, int height)
{
    auto *disp = lv_display_create(width, height);
    alignas(64) static uint8_t buf[480 * 16 * 2];
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp, buf, nullptr, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, [](lv_display_t *d, const lv_area_t *a, uint8_t *src) {
        const unsigned w = lv_area_get_width(a);
        const int pitch = lv_display_get_horizontal_resolution(d);
        for (int y = a->y1; y <= a->y2; ++y) {
            memcpy(panelImage + y * pitch + a->x1, src, 2 * w);
            src += 2 * w;
            areaPixels += w;
        }
        lv_display_flush_ready(d);
    });
    auto *scr = lv_screen_active();
    auto box = [](lv_obj_t *parent, int y, int h, unsigned color) {
        auto *obj = lv_obj_create(parent);
        lv_obj_remove_style_all(obj);
        lv_obj_set_size(obj, lv_pct(100), h);
        lv_obj_set_pos(obj, 0, y);
        lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
        return obj;
    };
    constexpr int statusHeight = 22; // HorizonBoard compact metrics
    auto *timeLabel = lv_label_create(box(scr, 0, statusHeight, 0x213547));
    lv_label_set_text(timeLabel, "12:00");
    auto *page = hzMakePageBody(scr, statusHeight, height);
    box(page, statusHeight, height - statusHeight, 0x113355);
    lv_refr_now(disp);
    uint32_t kept = 0, full = 0;
    for (unsigned i = 0; i < 12; ++i) {
        areaPixels = 0;
        assert(hzKeepStatus(scr, timeLabel, page));
        auto *body = box(page, statusHeight, height - statusHeight, i % 2 ? 0xab0000 : 0x003355);
        lv_label_set_text(lv_label_create(body), i % 2 ? "Contacts" : "Menu");
        lv_refr_now(disp);
        lv_area_t coords;
        lv_obj_get_coords(body, &coords);
        assert(coords.x1 == 0 && coords.y1 == statusHeight && coords.y2 == height - 1 && coords.x2 == width - 1);
        kept += areaPixels;
        memcpy(retainedImage, panelImage, sizeof(panelImage));
        areaPixels = 0;
        lv_obj_invalidate(scr);
        lv_refr_now(disp);
        full += areaPixels;
        assert(!memcmp(panelImage, retainedImage, sizeof(panelImage)));
    }
    printf("Status %dx%d: %u pixels retained path vs %u full (%u transitions)\n",width,height,kept,full,12u);
    assert(kept && kept < full);
    assert(kept == uint32_t(width * (height - statusHeight) * 12));
    assert(hzKeepStatus(scr, timeLabel, page));
    lv_label_set_text(timeLabel, "12:01");
    box(page, statusHeight, height - statusHeight, 0x111111);
    lv_refr_now(disp);
    assert(memcmp(panelImage, retainedImage, sizeof(uint16_t) * width * statusHeight));
    memcpy(retainedImage, panelImage, sizeof(panelImage));
    lv_obj_invalidate(scr);
    lv_refr_now(disp);
    assert(!memcmp(panelImage, retainedImage, sizeof(panelImage)));
    lv_display_delete(disp);
}
}

namespace {
unsigned flushes = 0;
unsigned polls = 0;

void testSleepingDisplay()
{
    auto *display = lv_display_create(64, 64);
    alignas(64) static uint8_t pixels[64 * 64 * 4];
    lv_display_set_buffers(display, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, [](lv_display_t *d, const lv_area_t *, uint8_t *) {
        ++flushes;
        lv_display_flush_ready(d);
    });
    auto *poll = lv_timer_create([](lv_timer_t *) { ++polls; }, 20, nullptr);
    auto step = [] { lv_tick_inc(50); lv_timer_handler(); };
    step();
    assert(flushes > 0);
    auto *label = lv_label_create(lv_display_get_screen_active(display));
    for (unsigned cycle = 0; cycle < 3; ++cycle) {
        lv_obj_invalidate(label); // pending frame at the sleep boundary
        const unsigned before = flushes, ticks = polls;
        horizonDisplayRefresh(display, false);
        for (unsigned i = 0; i < 40; ++i) {
            lv_label_set_text(label, i % 2 ? "A" : "B");
            step();
        }
        assert(flushes == before && polls > ticks);
        horizonDisplayRefresh(display, true);
        assert(flushes > before && lv_display_is_invalidation_enabled(display));
        const unsigned awake = flushes;
        lv_obj_invalidate(label);
        step();
        assert(flushes > awake);
    }
    lv_timer_delete(poll);
    lv_display_delete(display);
}
}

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
    hzDisplay35().sample(indev, data->state == LV_INDEV_STATE_PRESSED, lv_tick_get());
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
    testSleepingDisplay();
    statusTransition(480,320);
    statusTransition(320,480);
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
    lv_obj_add_event_cb(button, [](lv_event_t *) { ++actions; hzDisplay35().open(lv_indev_active(), 2, 4, lv_tick_get()); }, LV_EVENT_CLICKED, nullptr);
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
    hzDisplay35().sent(1, lv_tick_get(), true);
    assert(hzDisplay35().last.touch && hzDisplay35().last.hold == 20);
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
