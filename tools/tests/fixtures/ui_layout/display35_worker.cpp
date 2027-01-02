// Exercise the production driver on two host threads. Simulate the FreeRTOS
// binary semaphores and a slow DMA consumer. No ESP32 timing assumptions.
#include <algorithm>
#include <cassert>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <thread>

struct Buffer { uint8_t *data; unsigned data_size; };
struct lv_display_t {
    Buffer buf;
    uint8_t *second = nullptr;
    bool last = false;
};
struct lv_area_t { int x1, y1, x2, y2; };
constexpr int LV_DISPLAY_RENDER_MODE_PARTIAL = 0;
Buffer *lv_display_get_buf_active(lv_display_t *d) { return &d->buf; }
void lv_display_set_buffers(lv_display_t *d, uint8_t *a, uint8_t *b, unsigned len, int)
{
    d->buf = {a, len};
    d->second = b;
}
bool lv_display_flush_is_last(lv_display_t *d) { return d->last; }
unsigned ready = 0;
const auto gui = std::this_thread::get_id();
void lv_display_flush_ready(lv_display_t *)
{
    assert(std::this_thread::get_id() == gui);
    ++ready;
}

struct Signal {
    std::mutex mutex;
    std::condition_variable event;
    bool available = false, quit = false;
};
using SemaphoreHandle_t = Signal *;
constexpr unsigned pdPASS = 1, portMAX_DELAY = ~0u;
Signal signals[2];
unsigned allocated = 0;
std::thread workerThread;
Signal *xSemaphoreCreateBinary()
{
    assert(allocated < 2);
    return &signals[allocated++];
}
void vSemaphoreDelete(Signal *) { assert(false); }
void xSemaphoreGive(Signal *s)
{
    std::lock_guard<std::mutex> guard(s->mutex);
    assert(!s->available);
    s->available = true;
    s->event.notify_one();
}
struct StopWorker {};
int xSemaphoreTake(Signal *s, unsigned)
{
    std::unique_lock<std::mutex> lock(s->mutex);
    s->event.wait(lock, [s] { return s->available || s->quit; });
    if (s->quit) throw StopWorker{};
    s->available = false;
    return pdPASS;
}
int xTaskCreate(void (*fn)(void *), const char *, int, void *obj, int, void *)
{
    workerThread = std::thread([=] {
        try { fn(obj); } catch (const StopWorker &) {}
    });
    return pdPASS;
}
struct ISpiLock { struct Guard { Guard() {} ~Guard() {} }; };
unsigned sent = 0;
uint32_t millis() { return sent; }

struct Panel {
    int remaining = 0;
    bool active = false;
    uint16_t *src = nullptr;
    unsigned background = 0;

    void startWrite() { assert(!active); active = true; }
    void setAddrWindow(int x, int y, int w, int h)
    {
        assert(active && x == 0 && y >= 0);
        remaining = w * h;
        assert(remaining > 0 && remaining <= 7680);
    }
    void writePixelsDMA(uint16_t *p, int n)
    {
        assert(active && !src && n == remaining);
        src = p;
    }
    void waitDMA()
    {
        if (std::this_thread::get_id() != gui) ++background;
        std::this_thread::yield();
        ++sent;
        for (int i = 0; i < remaining; ++i) assert(src[i] == uint16_t(sent));
        src = nullptr;
    }
    void endWrite() { assert(active && !src); active = false; }
};

#include "horizon/HzDisplayTransfer.h"

int main()
{
    alignas(64) uint16_t ram[38400] = {};
    lv_display_t d{{reinterpret_cast<uint8_t *>(ram), sizeof ram}};
    Panel screen;
    HzDisplayTransfer<Panel> driver;
    uint32_t total = 0, serial = 0;
    hzDisplay35().select(HzDisplay35::Dma, 0);
    for (unsigned run = 0; run < 100; ++run) {
        assert(driver.configure(&d, &screen, true));
        uint16_t *buf[2] = {ram, reinterpret_cast<uint16_t *>(d.second)};
        for (unsigned count = 1; count <= 20; ++count) {
            hzDisplay35().open(nullptr, 2, 4, millis());
            for (unsigned j = 0; j < count; ++j) {
                int w = run % 2 ? 480 : 320, h = 1 + ((run + j) % 16);
                int y = 16 * j;
                lv_area_t area{0, y, w - 1, y + h - 1};
                d.last = j == count - 1;
                // LVGL can draw in the alternate buffer before waiting for
                // the previous transfer. Only then can it submit this one.
                uint16_t *out = buf[serial % 2];
                std::fill(out, out + w * h, uint16_t(++serial));
                driver.wait();
                driver.flush(&d, &area, reinterpret_cast<uint8_t *>(out));
                total += w * h;
            }
            assert(hzDisplay35().last.blocks == count);
        }
        assert(driver.configure(&d, &screen, false));
        assert(!d.second && d.buf.data_size == sizeof ram);
    }
    {
        std::lock_guard<std::mutex> guard(signals[0].mutex);
        signals[0].quit = true;
        signals[0].event.notify_one();
    }
    workerThread.join();
    assert(sent == serial && !screen.active && hzDisplay35().pixels == total);
    assert(ready == 2000 && screen.background == 19000);
    printf("%u transitions, %u stripes, %u worker, %u validated pixels\n",
           ready, serial, screen.background, total);
}
