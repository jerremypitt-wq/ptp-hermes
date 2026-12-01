"""Pinned patch lifecycle and internal-object allocation; not ESP/hardware proof."""
from pathlib import Path
import hashlib
import importlib.util
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
def module(name):
 spec=importlib.util.spec_from_file_location(name,ROOT/'fw'/f'{name}.py')
 obj=importlib.util.module_from_spec(spec);spec.loader.exec_module(obj);return obj
patch=module('rgb_cache');manager=module('overlay')
SOURCE=(ROOT/'tools/tests/fixtures/rgb_cache/Bus_RGB.cpp').read_bytes()
class RgbCache(unittest.TestCase):
 def test_pinned_apply_repeat_revert_and_unknown_source(self):
  self.assertEqual(hashlib.sha256(SOURCE).hexdigest(),patch.SOURCE_HASH)
  for newline in (b'\n',b'\r\n'):
   with tempfile.TemporaryDirectory() as folder:
    root=Path(folder)/'LovyanGFX';path=root/patch.RELATIVE;path.parent.mkdir(parents=True)
    raw=SOURCE.replace(b'\n',newline);path.write_bytes(raw)
    self.assertEqual(patch.installed(folder),[root])
    for item in patch.prepare(root,manager):manager.apply_managed(item,False)
    changed=path.read_bytes()
    self.assertIn(b'ESP_INTR_FLAG_SHARED | ESP_INTR_FLAG_IRAM',changed)
    handler=changed.split(b'IRAM_ATTR void Bus_RGB::lcd_default_isr_handler',1)[1].split(b'static void _gpio_pin_sig',1)[0]
    self.assertNotIn(b'getDev(',handler);self.assertNotIn(b'config()',handler)
    self.assertEqual(patch.prepare(root,manager)[0]['state'],'patched')
    for item in patch.prepare(root,manager,True):manager.revert_managed(item,False)
    self.assertEqual(path.read_bytes(),raw)
    path.write_bytes(raw+b'// unknown revision\n')
    with self.assertRaises(ValueError):patch.prepare(root,manager)
 def test_actual_patched_isr_without_config_or_flash_helpers(self):
  patched=manager.replace_checked(SOURCE,patch.PATCHES)
  start=patched.index(b'  IRAM_ATTR void Bus_RGB::lcd_default_isr_handler')
  end=patched.index(b'  static void _gpio_pin_sig',start)
  handler=patched[start:end].decode()
  source=r'''#include <cstdint>
#include <cassert>
#define IRAM_ATTR
constexpr unsigned LCD_LL_EVENT_VSYNC_END=1;
struct Value { unsigned val=0; };
struct Lcd { Value lc_dma_int_st,lc_dma_int_clr; } LCD_CAM;
struct Channel { struct { struct { int out_rst=0; } conf0; struct { uintptr_t addr=0;int start=0; } link; } out; };
struct { Channel channel[2]; } GDMA;
struct Bus_RGB {
 int _dma_ch=1,_dmadesc_restart=0;
 static void lcd_default_isr_handler(void *);
};
''' + handler + r'''
int main(){
 Bus_RGB bus;
 LCD_CAM.lc_dma_int_st.val=1;
 Bus_RGB::lcd_default_isr_handler(&bus);
 assert(LCD_CAM.lc_dma_int_clr.val==1);
 assert(GDMA.channel[1].out.link.start==1);
 assert(GDMA.channel[1].out.link.addr==(uintptr_t)&bus._dmadesc_restart);
 assert(GDMA.channel[0].out.link.start==0);
 GDMA.channel[1].out.link.start=0;LCD_CAM.lc_dma_int_st.val=0;
 Bus_RGB::lcd_default_isr_handler(&bus);assert(GDMA.channel[1].out.link.start==0);
}
'''
  with tempfile.TemporaryDirectory() as folder:
   p=Path(folder);(p/'main.cpp').write_text(source)
   subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror',str(p/'main.cpp'),'-o',str(p/'test')],check=True)
   subprocess.run([str(p/'test')],check=True)
 def test_internal_allocation_used_by_template_new(self):
  with tempfile.TemporaryDirectory() as folder:
   p=Path(folder)
   (p/'esp_heap_caps.h').write_text('''#pragma once
#include <cstdlib>
constexpr int MALLOC_CAP_INTERNAL=1,MALLOC_CAP_8BIT=2;
inline int flags=0,allocations=0,frees=0;
inline void *heap_caps_malloc(size_t size,int caps){flags=caps;++allocations;return std::malloc(size);}
inline void heap_caps_free(void *p){++frees;std::free(p);}
''')
   (p/'main.cpp').write_text('''#include "germes/GermesRgbAllocation.h"
#include <cassert>
struct Base { virtual ~Base()=default; };
struct Panel : Base, GermesRgbAllocation { char driverState[1024]; };
template<class T> T *driver(){return new T;}
int main(){auto *panel=driver<Panel>();assert(allocations==1 && flags==3);delete panel;assert(frees==1);}
''')
   subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-I',str(p),'-I',str(ROOT/'src'),str(p/'main.cpp'),'-o',str(p/'test')],check=True)
   subprocess.run([str(p/'test')],check=True)
  for panel in ('50','70'):
   source=(ROOT/f'variants/elecrow-adv-{panel}/config.h').read_text()
   self.assertIn('public lgfx::LGFX_Device, public GermesRgbAllocation',source)
  self.assertNotIn('GermesRgbAllocation',(ROOT/'variants/elecrow-adv-35/config.h').read_text())
if __name__=='__main__':unittest.main()
