#pragma once

#include "horizon/HzDisplay35.h"

// One GUI producer, one sleeping worker. The LVGL flush wait callback joins
// the previous transfer before the other buffer can be handed off. The last
// block is always synchronous, including a single-rectangle repaint. A mode
// switch, map rotation or sleep therefore never races a previous frame.
template<class Panel> class HzDisplayTransfer {
  public:
    bool configure(lv_display_t *display, Panel *panel, bool enable)
    {
        wait();
        if (enable == enabled) return true;
        if (enable) {
            auto *buf = lv_display_get_buf_active(display);
            if (!buf || !buf->data || buf->data_size < 2 * kStripeBytes) return false;
            if (!startWorker()) return false;
            screen = panel;
            original = buf->data;
            capacity = buf->data_size;
            // LVGL renders RGB565 in PSRAM. LovyanGFX converts the pixels to
            // the panel's three-byte SPI format in internal DMA-capable RAM.
            lv_display_set_buffers(display, original, original + kStripeBytes, kStripeBytes,
                                   LV_DISPLAY_RENDER_MODE_PARTIAL);
        } else {
            lv_display_set_buffers(display, original, nullptr, capacity, LV_DISPLAY_RENDER_MODE_PARTIAL);
        }
        enabled = enable;
        return true;
    }

    void flush(lv_display_t *display, const lv_area_t *area, uint8_t *data)
    {
        wait();
        x = area->x1;
        y = area->y1;
        width = area->x2 - x + 1;
        height = area->y2 - y + 1;
        source = reinterpret_cast<uint16_t *>(data);
        if (!lv_display_flush_is_last(display)) {
            pending = true;
            xSemaphoreGive(queued);
            return;
        }
        send();
        hzDisplay35().sent(width * height, finished, true);
        lv_display_flush_ready(display);
    }

    void wait()
    {
        if (!pending) return;
        while (xSemaphoreTake(done, portMAX_DELAY) != pdPASS) {}
        pending = false;
        hzDisplay35().sent(width * height, finished, false);
    }

  private:
    // Limit the time a display transaction occupies the bus to 16 full-width rows in landscape.
    static constexpr uint32_t kStripeBytes = 480u * 16u * sizeof(uint16_t);
    Panel *screen = nullptr;
    uint8_t *original = nullptr;
    uint32_t capacity = 0;
    SemaphoreHandle_t queued = nullptr, done = nullptr;
    bool enabled = false, pending = false;
    uint16_t *source = nullptr;
    int32_t x = 0, y = 0, width = 0, height = 0;
    uint32_t finished = 0;

    bool startWorker()
    {
        if (queued) return true;
        queued = xSemaphoreCreateBinary();
        done = xSemaphoreCreateBinary();
        if (queued && done && xTaskCreate(worker, "hz-spi", 4096, this, 1, nullptr) == pdPASS)
            return true;
        if (queued) vSemaphoreDelete(queued);
        if (done) vSemaphoreDelete(done);
        queued = done = nullptr;
        return false;
    }

    static void worker(void *arg)
    {
        auto *self = static_cast<HzDisplayTransfer *>(arg);
        for (;;) {
            if (xSemaphoreTake(self->queued, portMAX_DELAY) != pdPASS) continue;
            self->send();
            xSemaphoreGive(self->done);
        }
    }

    void send()
    {
        ISpiLock::Guard bus;
        screen->startWrite();
        screen->setAddrWindow(x, y, width, height);
        screen->writePixelsDMA(source, width * height);
        screen->waitDMA();
        screen->endWrite();
        finished = millis();
    }
};
