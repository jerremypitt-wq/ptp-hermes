"""Compile production bus wrapper with captured IDF APIs; not a board/ISR test."""
from pathlib import Path
import gzip
import hashlib
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
BUS=r'''#pragma once
#include <cstdint>
namespace lgfx {
struct Panel {int width()const{return 800;} int height()const{return 480;}};
class Bus_RGB {
public:
 struct config_t {
  Panel* panel=nullptr; uint32_t freq_write=16000000;
  int hsync_pulse_width=4,hsync_back_porch=8,hsync_front_porch=8;
  int vsync_pulse_width=4,vsync_back_porch=8,vsync_front_porch=8;
  int hsync_polarity=0,vsync_polarity=0,de_idle_high=0,pclk_idle_high=1;
  int pin_hsync=40,pin_vsync=41,pin_henable=42,pin_pclk=39;
  int pin_data[16]={21,47,48,45,38,9,10,11,12,13,14,7,17,18,3,46};
 };
 virtual bool init(){return false;} virtual void release(){} virtual uint8_t* getDMABuffer(uint32_t){return nullptr;}
 void config(config_t c){cfg=c;} const config_t& config()const{return cfg;}
private: config_t cfg;
};
}
'''
API=r'''#pragma once
#include <cstddef>
#include <cstdint>
using esp_err_t=int; constexpr int ESP_OK=0,ESP_ERR_NO_MEM=1,LCD_CLK_SRC_DEFAULT=0;
using esp_lcd_panel_handle_t=void*;
struct esp_lcd_rgb_panel_config_t {
 int clk_src=0;
 struct {uint32_t pclk_hz=0;int h_res=0,v_res=0,hsync_pulse_width=0,hsync_back_porch=0,hsync_front_porch=0,vsync_pulse_width=0,vsync_back_porch=0,vsync_front_porch=0;
  struct {int hsync_idle_low=0,vsync_idle_low=0,de_idle_high=0,pclk_active_neg=0;} flags;
 }timings;
 size_t data_width=0,bits_per_pixel=0,num_fbs=0,bounce_buffer_size_px=0,dma_burst_size=0;
 int hsync_gpio_num=0,vsync_gpio_num=0,de_gpio_num=0,pclk_gpio_num=0,disp_gpio_num=0,data_gpio_nums[16]={};
 struct {int fb_in_psram=0,bb_invalidate_cache=0;}flags;
};
inline esp_lcd_rgb_panel_config_t captured;
inline uint8_t frame[800*480*2];
inline int fail=0,creates=0,deletes=0,resets=0,starts=0;
inline int esp_lcd_new_rgb_panel(const esp_lcd_rgb_panel_config_t* c,void** h){captured=*c;++creates;if(fail==1)return 1;*h=frame;return 0;}
inline int esp_lcd_rgb_panel_get_frame_buffer(void*,unsigned n,void** f){if(n!=1)return 1;*f=(fail==3)?nullptr:frame;return fail==2?1:0;}
inline int esp_lcd_panel_reset(void*){++resets;return fail==4?1:0;}
inline int esp_lcd_panel_init(void*){++starts;return fail==5?1:0;}
inline int esp_lcd_panel_del(void*){++deletes;return 0;}
inline const char* esp_err_to_name(int){return "test error";}
'''
MAIN=r'''
#include "horizon/HorizonRgbBus.h"
#include <cassert>
int main(){
 lgfx::Panel p; HorizonRgbBus bus; lgfx::Bus_RGB::config_t cfg; cfg.panel=&p;bus.config(cfg);
 for(int error=1;error<=5;++error){fail=error;int before=deletes;assert(!bus.init());assert(!bus.getDMABuffer(0));assert(deletes==before+(error!=1));bus.release();}
 fail=0;for(auto& byte:frame)byte=255;
 assert(bus.init());assert(bus.getDMABuffer(0)==frame);
 for(auto byte:frame)assert(byte==0);
 assert(captured.bounce_buffer_size_px==8000 && captured.num_fbs==1);
 assert(captured.flags.fb_in_psram==1 && captured.flags.bb_invalidate_cache==0);
 assert(captured.data_width==16 && captured.bits_per_pixel==16 && captured.dma_burst_size==64);
 assert(captured.timings.pclk_hz==16000000 && captured.timings.flags.pclk_active_neg==1);
 assert(captured.timings.flags.hsync_idle_low==1 && captured.timings.flags.vsync_idle_low==1);
 assert(captured.disp_gpio_num==-1);
 for(int i=0;i<16;++i)assert(captured.data_gpio_nums[i]==cfg.pin_data[i^8]);
 int before=creates;assert(bus.init());assert(creates==before);
 before=deletes;bus.release();bus.release();assert(deletes==before+1);
}
'''
class NativeBus(unittest.TestCase):
 def test_lifetime_mapping_and_no_direct_registers(self):
  with tempfile.TemporaryDirectory() as d:
   p=Path(d);h=p/'lgfx/v1/platforms/esp32s3/Bus_RGB.hpp';h.parent.mkdir(parents=True);h.write_text(BUS)
   (p/'sdkconfig.h').write_text('#pragma once\n')
   (p/'esp_idf_version.h').write_text('#define ESP_IDF_VERSION_MAJOR 5\n')
   (p/'esp_lcd_panel_rgb.h').write_text(API);(p/'esp_lcd_panel_ops.h').write_text('#pragma once\n')
   (p/'esp_log.h').write_text('#define ESP_LOGE(...) ((void)0)\n#define ESP_LOGI(...) ((void)0)\n')
   cpp=p/'main.cpp';cpp.write_text(MAIN)
   flags=['-DHORIZON_PACKET_LINK','-DCONFIG_LCD_RGB_ISR_IRAM_SAFE=1','-DCONFIG_SPIRAM_FETCH_INSTRUCTIONS=1','-DCONFIG_SPIRAM_RODATA=1']
   command=['g++','-std=c++17','-Wall','-Wextra','-Werror','-I',str(p),'-I',str(ROOT/'src'),str(cpp),'-o',str(p/'test')]
   subprocess.run(command+flags,check=True);subprocess.run([str(p/'test')],check=True)
   result=subprocess.run(command+flags[:-1],capture_output=True,text=True)
   self.assertNotEqual(result.returncode,0);self.assertIn('requires the hybrid IDF build',result.stderr)
  code=(ROOT/'src/horizon/HorizonRgbBus.h').read_text()
  for unsafe in ('GDMA.channel','LCD_CAM.','ESP_INTR_FLAG_IRAM','esp_intr_alloc'):self.assertNotIn(unsafe,code)
 def test_actual_idf_551_public_headers(self):
  # Actual Espressif API layouts/signatures, only low-level HAL types are stubs.
  with tempfile.TemporaryDirectory() as d:
   p=Path(d);h=p/'lgfx/v1/platforms/esp32s3/Bus_RGB.hpp';h.parent.mkdir(parents=True);h.write_text(BUS)
   hashes={
    'esp_lcd_panel_rgb':'7fb8382ad2fab5fd532461430311e306a82481a31807b901c1a4077cdc212849',
    'esp_lcd_panel_ops':'2cc727af0440b4e8797092b9cdcae05fc6ef17ca1c6a8d5cb54486b8d7a219cc'}
   for name,digest in hashes.items():
    data=gzip.decompress((ROOT/('tools/tests/fixtures/rgb/'+name+'-v5.5.1.h.gz')).read_bytes())
    self.assertEqual(hashlib.sha256(data).hexdigest(),digest)
    (p/(name+'.h')).write_bytes(data)
   (p/'hal').mkdir();(p/'soc').mkdir()
   (p/'soc/soc_caps.h').write_text('#define SOC_LCD_RGB_SUPPORTED 1\n#define SOC_LCDCAM_RGB_DATA_WIDTH 16\n')
   (p/'hal/lcd_types.h').write_text('#pragma once\nusing lcd_clock_source_t=int; constexpr int LCD_CLK_SRC_DEFAULT=0; using lcd_color_space_t=int; using lcd_color_range_t=int; using lcd_yuv_sample_t=int; using lcd_yuv_conv_std_t=int;\n')
   (p/'esp_lcd_types.h').write_text('#pragma once\n#include <cstddef>\nstruct esp_lcd_panel_t; using esp_lcd_panel_handle_t=esp_lcd_panel_t*;\n')
   (p/'esp_err.h').write_text('#pragma once\nusing esp_err_t=int; constexpr int ESP_OK=0,ESP_ERR_NO_MEM=1; inline const char* esp_err_to_name(int){return "error";}\n')
   (p/'esp_idf_version.h').write_text('#define ESP_IDF_VERSION_MAJOR 5\n')
   (p/'sdkconfig.h').write_text('#define CONFIG_LCD_RGB_ISR_IRAM_SAFE 1\n#define CONFIG_SPIRAM_FETCH_INSTRUCTIONS 1\n#define CONFIG_SPIRAM_RODATA 1\n')
   (p/'esp_log.h').write_text('#define ESP_LOGE(...) ((void)0)\n#define ESP_LOGI(...) ((void)0)\n')
   cpp=p/'real.cpp';cpp.write_text('#include "horizon/HorizonRgbBus.h"\nHorizonRgbBus bus;\n')
   subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-DHORIZON_PACKET_LINK','-I',str(p),'-I',str(ROOT/'src'),'-fsyntax-only',str(cpp)],check=True)
if __name__=='__main__':unittest.main()
