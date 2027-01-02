#pragma once
// ESP-IDF owns DMA, interrupt state, framebuffer and SRAM bounce buffers.
// No edits to Lovyan's ISR or allocations of ISR objects in external memory.
#include <lgfx/v1/platforms/esp32s3/Bus_RGB.hpp>
#if !defined(HORIZON_BOARD_GENERIC_PC)
#include <esp_idf_version.h>
#endif

#if !defined(HORIZON_BOARD_GENERIC_PC) && ESP_IDF_VERSION_MAJOR >= 5 && defined(HORIZON_PACKET_LINK)
#include <sdkconfig.h>
#include <esp_lcd_panel_rgb.h>
#include <esp_lcd_panel_ops.h>
#include <esp_log.h>
#include <cstring>

#if !CONFIG_LCD_RGB_ISR_IRAM_SAFE || !CONFIG_SPIRAM_FETCH_INSTRUCTIONS || !CONFIG_SPIRAM_RODATA
#error "Horizon RGB requires the hybrid IDF build with IRAM-safe native RGB and PSRAM XIP"
#endif

class HorizonRgbBus : public lgfx::Bus_RGB
{
  public:
    bool init() override
    {
        if (handle) return true;
        const auto &c = config();
        if (!c.panel || c.panel->width() != 800 || c.panel->height() != 480) return false;
        esp_lcd_rgb_panel_config_t native = {};
        native.clk_src = LCD_CLK_SRC_DEFAULT;
        native.timings.pclk_hz = c.freq_write;
        native.timings.h_res = c.panel->width();
        native.timings.v_res = c.panel->height();
        native.timings.hsync_pulse_width = c.hsync_pulse_width;
        native.timings.hsync_back_porch = c.hsync_back_porch;
        native.timings.hsync_front_porch = c.hsync_front_porch;
        native.timings.vsync_pulse_width = c.vsync_pulse_width;
        native.timings.vsync_back_porch = c.vsync_back_porch;
        native.timings.vsync_front_porch = c.vsync_front_porch;
        native.timings.flags.hsync_idle_low = !c.hsync_polarity;
        native.timings.flags.vsync_idle_low = !c.vsync_polarity;
        native.timings.flags.de_idle_high = c.de_idle_high;
        // Lovyan programs lcd_ck_out_edge from pclk_idle_high, not pclk_active_neg.
        native.timings.flags.pclk_active_neg = c.pclk_idle_high;
        native.data_width = 16;
        native.bits_per_pixel = 16;
        native.num_fbs = 1;
        native.bounce_buffer_size_px = 800 * 10; // two 16 KB DMA buffers in SRAM
        native.dma_burst_size = 64;
        native.hsync_gpio_num = c.pin_hsync;
        native.vsync_gpio_num = c.pin_vsync;
        native.de_gpio_num = c.pin_henable;
        native.pclk_gpio_num = c.pin_pclk;
        native.disp_gpio_num = -1;
        // Panel_RGB stores byte-swapped RGB565. Preserve stock Bus_RGB's 8-bit permutation.
        for (int bit = 0; bit < 16; ++bit) native.data_gpio_nums[bit] = c.pin_data[bit ^ 8];
        native.flags.fb_in_psram = 1;
        // Cache invalidation here can discard concurrent CPU writes. Leave it disabled.
        native.flags.bb_invalidate_cache = 0;
        esp_err_t error = esp_lcd_new_rgb_panel(&native, &handle);
        void *nativeFrame = nullptr;
        if (error == ESP_OK) error = esp_lcd_rgb_panel_get_frame_buffer(handle, 1, &nativeFrame);
        if (error == ESP_OK) frame = static_cast<uint8_t *>(nativeFrame);
        if (error == ESP_OK && !frame) error = ESP_ERR_NO_MEM;
        if (error == ESP_OK) {
            std::memset(frame, 0, 800 * 480 * 2); // no uninitialized frame during start
            error = esp_lcd_panel_reset(handle);
        }
        if (error == ESP_OK) error = esp_lcd_panel_init(handle);
        if (error != ESP_OK) {
            ESP_LOGE("HorizonRGB", "native RGB init failed: %s", esp_err_to_name(error));
            release();
            return false; // no silent fallback to the unsafe direct-PSRAM scanout
        }
        ESP_LOGI("HorizonRGB", "native RGB565: PCLK=%lu, SRAM bounce=2x16000, XIP enabled", (unsigned long)c.freq_write);
        return true;
    }

    uint8_t *getDMABuffer(uint32_t) override { return frame; }
    void release() override
    {
        if (handle) esp_lcd_panel_del(handle);
        handle = nullptr;
        frame = nullptr;
    }

  private:
    esp_lcd_panel_handle_t handle = nullptr;
    uint8_t *frame = nullptr; // owned by IDF, not Panel_RGB or this wrapper
};
#else
// Legacy standalone Arduino 2.x is not the supported native-radio firmware build.
using HorizonRgbBus = lgfx::Bus_RGB;
#endif
