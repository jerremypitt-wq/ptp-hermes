"""Compile the patched, pinned driver allocation branch (not a GPU/board test)."""
from pathlib import Path
import gzip
import hashlib
import subprocess
import tempfile
import unittest
import test_deviceui_text as fixtures
manager, patch, ROOT = fixtures.manager, fixtures.patch, fixtures.ROOT

class RGBDraw(unittest.TestCase):
    def test_managed_driver_and_real_allocation_branch(self):
        source = gzip.decompress((ROOT/'tools/tests/fixtures/rgb/LGFXDriver.h.gz').read_bytes())
        self.assertEqual(hashlib.sha256(source).hexdigest(), patch.DRAW_HASH)
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            fixtures.TextPatch().populate(root, 'upstream')
            header = root/'include/graphics/driver/LGFXDriver.h'
            header.parent.mkdir(parents=True); header.write_bytes(source)
            for _ in range(2):
                for item in patch.prepare(root, manager): manager.apply_managed(item, False)
            changed = header.read_text()
            a = changed.index('#if defined(USE_DOUBLE_BUFFER) // speedup drawing')
            b = changed.index('\n#else\n#ifdef LGFX_BUFSIZE', a)
            # Compile the actual preprocessor selection, including its original PSRAM branch.
            branch = changed[a:b]+'\n#endif\n'
            harness = r'''
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#define LV_COLOR_DEPTH 16
#define BOARD_HAS_PSRAM
#define ILOG_INFO(...) ((void)0)
#define ILOG_DEBUG(...) ((void)0)
#define ILOG_CRIT(...) ((void)0)
using lv_color_t = uint32_t; // Deliberately not 2 bytes: LVGL 9 lv_color_t is not RGB565.
constexpr int MALLOC_CAP_INTERNAL=1, MALLOC_CAP_8BIT=2, LV_DISPLAY_RENDER_MODE_PARTIAL=3;
alignas(64) char memory[300000];
bool fail=false; int caps=0; size_t allocated=0,registered=0; int psramCalls=0;
void* heap_caps_aligned_alloc(size_t alignment,size_t n,int c) {
    assert(alignment==64); caps=c; allocated=n; return fail?nullptr:memory;
}
void* psram(size_t n) { ++psramCalls; allocated=n; return memory; }
#define LV_MEM_POOL_ALLOC(n) psram(n)
void lv_display_set_buffers(void*,void* first,void* second,size_t n,int mode) {
    assert(first==memory && second==nullptr && mode==3); registered=n;
}
struct ESPMock { int getFreePsram(){return 4000000;} int getMaxAllocPsram(){return 3000000;} } ESP;
struct Panel { int screenWidth=800,screenHeight=480; } panel;
struct Driver { void* display=nullptr; size_t bufsize=0; lv_color_t *buf1=nullptr,*buf2=nullptr;
 void init() { auto lgfx=&panel;
'''+branch+r'''
 }
};
int main(int argc,char**) {
 fail=argc>1; Driver driver; driver.init();
#ifdef HORIZON_PANEL_50
 assert(caps==3 && allocated==16000 && registered==16000 && psramCalls==0);
#else
 assert(caps==0 && psramCalls==1 && registered==allocated);
#endif
}
'''
            cpp=root/'draw.cpp'; cpp.write_text(harness)
            for panel in ('35','50','70'):
                exe=root/('draw'+panel)
                subprocess.run(['g++','-std=c++17','-Werror',f'-DHORIZON_PANEL_{panel}',str(cpp),'-o',str(exe)],check=True)
                subprocess.run([str(exe)],check=True)
                if panel=='50':
                    # Allocation failure must stop; never silently restore PSRAM contention.
                    result=subprocess.run(['bash','-c','ulimit -c 0; "$1" fail','_',str(exe)],capture_output=True)
                    self.assertNotEqual(result.returncode,0)
            header.write_bytes(source+b'// unknown upstream change\n')
            with self.assertRaises(ValueError): patch.prepare(root, manager)
            header.write_text(changed)
            for item in patch.prepare(root, manager,revert=True): manager.revert_managed(item,False)
            self.assertEqual(header.read_bytes(),source)

class RGBUpgrade(unittest.TestCase):
    def test_boot_and_sram_history_matrix(self):
        original = gzip.decompress((ROOT/'tools/tests/fixtures/rgb/LGFXDriver.h.gz').read_bytes())
        black = manager.replace_checked(original, patch.DRAW_BOOT_PATCHES)
        self.assertEqual(hashlib.sha256(black).hexdigest(), patch.DRAW_BLACK_HASH)
        sram = manager.replace_checked(original, patch.DRAW_PATCHES)
        desired = manager.replace_checked(sram, patch.DRAW_BOOT_PATCHES)
        # (current file, rollback baseline). None: legacy boot patch had no backup.
        cases = [(original,None), (black,None), (sram,original),
                 (desired,original), (desired,black)]
        for newline in (b'\n', b'\r\n'):
            for current, saved in cases:
                with self.subTest(crlf=newline==b'\r\n', current=current==black, saved=saved is not None):
                    with tempfile.TemporaryDirectory() as tmp:
                        header=Path(tmp)/'LGFXDriver.h'; backup=Path(str(header)+'.stock-horizon')
                        encode=lambda data:data.replace(b'\n',newline)
                        header.write_bytes(encode(current))
                        if saved is not None: backup.write_bytes(encode(saved))
                        for _ in range(3):
                            manager.apply_managed(patch.prepare_draw(header,manager),False)
                            # The later historical boot stage must now be a no-op.
                            self.assertNotIn(b'color565(0x3D, 0xDA, 0x83)',header.read_bytes())
                            self.assertEqual(header.read_bytes(),encode(desired))
                        manager.revert_managed(patch.prepare_draw(header,manager,revert=True),False)
                        self.assertEqual(header.read_bytes(),encode(saved if saved is not None else current))

    def test_overlay_cli_rebuilds_legacy_black_dependency(self):
        from test_overlay_storage import make_fw
        import sys
        def run_overlay(fw,*flags):
            return subprocess.run([sys.executable,str(ROOT/'fw/overlay.py'),'--fw',str(fw),*flags],capture_output=True,text=True)
        original=gzip.decompress((ROOT/'tools/tests/fixtures/rgb/LGFXDriver.h.gz').read_bytes())
        black=manager.replace_checked(original,patch.DRAW_BOOT_PATCHES)
        with tempfile.TemporaryDirectory() as tmp:
            fw=make_fw(Path(tmp)/'firmware')
            ui=fw/'.pio/libdeps/elecrow-adv-50-horizon/meshtastic-device-ui'
            fixtures.TextPatch().populate(ui,'upstream')
            header=ui/'include/graphics/driver/LGFXDriver.h'
            header.parent.mkdir(parents=True);header.write_bytes(black)
            for _ in range(2):
                result=run_overlay(fw,'--panel','50','--env','elecrow-adv-50-horizon')
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                self.assertIn(b'RGB draw buffer SRAM=',header.read_bytes())
                self.assertNotIn(b'color565(0x3D, 0xDA, 0x83)',header.read_bytes())
            result=run_overlay(fw,'--panel','50','--env','elecrow-adv-50-horizon','--revert')
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertEqual(header.read_bytes(),black)

    def test_unknown_edits_and_corrupt_backups_still_refused(self):
        original=gzip.decompress((ROOT/'tools/tests/fixtures/rgb/LGFXDriver.h.gz').read_bytes())
        black=manager.replace_checked(original,patch.DRAW_BOOT_PATCHES)
        with tempfile.TemporaryDirectory() as tmp:
            header=Path(tmp)/'LGFXDriver.h'
            header.write_bytes(black+b'// unknown edit\n')
            with self.assertRaises(ValueError): patch.prepare_draw(header,manager)
            self.assertFalse(Path(str(header)+'.stock-horizon').exists())
            header.write_bytes(black)
            Path(str(header)+'.stock-horizon').write_bytes(b'corrupt backup')
            with self.assertRaises(ValueError): patch.prepare_draw(header,manager)
            self.assertEqual(header.read_bytes(),black)

if __name__=='__main__': unittest.main()
