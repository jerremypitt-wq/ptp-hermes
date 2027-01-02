"""Exercise the actual 3.5-inch display accounting, not an ESP32 or a physical screen."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


def run_cpp(code):
    with tempfile.TemporaryDirectory() as tmp:
        exe = str(Path(tmp)/"screen")
        flags = ["-std=c++17", "-pthread", "-Wall", "-Wextra", "-Werror", "-Wformat-security", "-I", str(ROOT/"src")]
        if os.environ.get("HORIZON_DISPLAY_SANITIZE"):
            flags += ["-g", "-no-pie", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
        subprocess.run(["g++", *flags, "-x", "c++", "-", "-o", exe], input=code, text=True, check=True)
        subprocess.run([exe], check=True, timeout=45)


class Display35(unittest.TestCase):
    def test_only_same_active_root_can_keep_status(self):
        run_cpp(r"""
#include <cassert>
#include <stdint.h>
#include <vector>
struct lv_obj_t {lv_obj_t *parent=nullptr;std::vector<lv_obj_t*> children;};
lv_obj_t root,bar,clockLabel,body,field,keypad,other;
lv_obj_t *lv_screen_active(){return &root;}
lv_obj_t *lv_obj_get_parent(lv_obj_t *o){return o->parent;}
lv_obj_t *lv_obj_get_child(lv_obj_t *o,int n){return o->children.at(n);}
unsigned lv_obj_get_child_count(lv_obj_t *o){return o->children.size();}
int lv_obj_get_scroll_y(lv_obj_t *){return 0;}
int lv_obj_get_scroll_x(lv_obj_t *){return 0;}
void lv_obj_clean(lv_obj_t *o){assert(o==&body);o->children.clear();}
void lv_obj_delete(lv_obj_t *o){assert(o && o!=&bar && o==root.children.back());root.children.pop_back();}
#include "horizon/HzKeepStatus.h"
int main(){
    root.children={&bar,&body,&keypad};body.children={&field};
    bar.parent=&root;clockLabel.parent=&bar;
    assert(!hzKeepStatus(&other,&clockLabel,&body));
    assert(!hzKeepStatus(&root,nullptr,&body));
    assert(!hzKeepStatus(&root,&bar,&body));
    assert(!hzKeepStatus(&root,&clockLabel,&keypad));
    assert(!hzKeepStatus(&root,&clockLabel,nullptr));
    assert(root.children.size()==3 && body.children.size()==1);
    assert(hzKeepStatus(&root,&clockLabel,&body));
    assert(root.children.size()==2 && root.children.front()==&bar && body.children.empty());
}
""")

    def test_service_guard_and_modes(self):
        source = (ROOT/"src/horizon/HorizonUsbService.cpp").read_text()
        start = source.index('    if (!strcmp(commandLine, "HZSC/1 SCREEN")')
        end = source.index('#endif', start)
        run_cpp(r"""
#include "horizon/HzDisplay35.h"
#include <cstring>
#include <cassert>
#include <string>
struct Ui {bool menu=false;bool displayTrialAllowed() const{return menu;}} ui;
struct View {Ui* getUI(){return &ui;}} view,*serviceView=nullptr;
uint32_t millis(){return 100;}
uint32_t diagnosticRun(){return 12;}
std::string reply;
void writeLine(const char *s){reply=s;}
bool horizonDisplayTrial(HzDisplay35::Mode mode){hzDisplay35().select(mode,millis());return true;}
void handle(const char* commandLine){
""" + source[start:end] + r"""
}
int main(){
    handle("HZSC/1 SCREEN");
    assert(reply.find("run=0000000c t=100 mode=fast mhz=40")!=std::string::npos);
    handle("HZSC/1 SCREEN spi");
    assert(reply.find("ERROR SCREEN_BUSY")!=std::string::npos);
    serviceView=&view;
    handle("HZSC/1 SCREEN dma");
    assert(hzDisplay35().mode==HzDisplay35::Fast);
    ui.menu=true;
    handle("HZSC/1 SCREEN dma");
    assert(hzDisplay35().mode==HzDisplay35::Dma);
    handle("HZSC/1 SCREEN spiX");
    assert(hzDisplay35().mode==HzDisplay35::Dma && reply.find("SCREEN_MODE")!=std::string::npos);
    handle("HZSC/1 SCREEN spi");
    assert(hzDisplay35().boosted() && hzDisplay35().expired(60100));
}
""")

    def test_worker_and_ui_concurrently(self):
        run_cpp((ROOT/"tools/tests/fixtures/ui_layout/display35_worker.cpp").read_text())

    def test_two_draw_buffers_and_serialized_driver(self):
        run_cpp(r"""
#include "horizon/HzDisplay35.h"
#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>
struct lv_area_t {int x1,y1,x2,y2;};
struct Buffer {uint8_t *data;uint32_t data_size;};
bool last=false; int ready=0;
struct lv_display_t {
    Buffer buf;
    uint8_t *second=nullptr;
    void (*wait)(lv_display_t *)=nullptr;
};
Buffer* lv_display_get_buf_active(lv_display_t *d){return &d->buf;}
constexpr int LV_DISPLAY_RENDER_MODE_PARTIAL=1;
void lv_display_set_buffers(lv_display_t *d, uint8_t *p,uint8_t *q,uint32_t n,int){
    assert(!q || q>=p+n);d->buf={p,n};d->second=q;
}
void lv_display_set_flush_wait_cb(lv_display_t *d,void (*cb)(lv_display_t *)){d->wait=cb;}
bool lv_display_flush_is_last(lv_display_t*){return last;}
void lv_display_flush_ready(lv_display_t*){++ready;}
struct Bus {static bool locked;
    struct Guard {
        Guard(){assert(!locked);locked=true;}
        ~Guard(){assert(locked);locked=false;}
    };
};
bool Bus::locked=false;
using ISpiLock=Bus;
int steps=0;
uint32_t millis(){return ++steps;}
std::vector<int> order;
struct Panel {
    void startWrite(){assert(Bus::locked);order.push_back(1);}
    void setAddrWindow(int x,int y,int w,int h){assert(x==4 && w==4 && h==3);order.push_back(y);}
    void writePixelsDMA(uint16_t *p,int count){assert(count==12);order.push_back(p[0]);}
    void waitDMA(){assert(Bus::locked);order.push_back(2);}
    void endWrite(){assert(Bus::locked);order.push_back(3);}
};
struct Semaphore {bool set;};
using SemaphoreHandle_t=Semaphore*;
constexpr int pdPASS=1,portMAX_DELAY=999;
Semaphore pool[2]{}; int live=0;bool reject=true;
SemaphoreHandle_t xSemaphoreCreateBinary(){return &pool[live++];}
void vSemaphoreDelete(SemaphoreHandle_t){--live;}
void xSemaphoreGive(SemaphoreHandle_t s){assert(!s->set);s->set=true;}
void (*job)(void*)=nullptr;
void *ctx=nullptr;
int xTaskCreate(void (*fn)(void*),const char*,unsigned,void *p,int,void*){
    job=fn;ctx=p;return reject ? 0 : pdPASS;
}
// Run the worker only when the GUI waits, then suspend it on the next wait.
bool running=false;
int xSemaphoreTake(SemaphoreHandle_t s,int){
    assert(!Bus::locked);
    if(!s->set && running) throw 42;
    if(!s->set){
        running=true;
        try{job(ctx);}catch(int i){assert(i==42);}
        running=false;
    }
    assert(s->set);s->set=false;return 1;
}
#include "horizon/HzDisplayTransfer.h"
int main(){
    alignas(64) static uint8_t ram[76800];
    lv_display_t screen{{ram,sizeof ram}};
    Panel panel;
    HzDisplayTransfer<Panel> io;
    assert(!io.configure(&screen,&panel,true) && !live && !screen.second);
    reject=false;
    assert(io.configure(&screen,&panel,true) && screen.second && live==2);
    assert(screen.buf.data_size*2<=sizeof ram);
    ram[0]=11;screen.second[0]=22;
    lv_area_t a{4,10,7,12};
    io.flush(&screen,&a,ram);
    a.y1=20;a.y2=22;
    assert(order.empty() && ready==0);
    io.wait();
    assert((order==std::vector<int>{1,10,11,2,3}));
    last=true;io.flush(&screen,&a,screen.second);
    assert((order==std::vector<int>{1,10,11,2,3,1,20,22,2,3}));
    assert(ready==1 && hzDisplay35().pixels==24 && hzDisplay35().blocks==2);
    io.wait();
    assert(io.configure(&screen,&panel,false));
    assert(!screen.second && screen.buf.data_size==sizeof ram && screen.buf.data==ram);
    assert(io.configure(&screen,&panel,true) && live==2);
}
""")

    def test_touch_to_complete_frame_and_modes(self):
        run_cpp(r"""
#include "horizon/HzDisplay35.h"
#include <cassert>
#include <cstring>
int main(){
    HzDisplay35 d;
    int input;
    assert(d.mode==HzDisplay35::Fast && d.period(false,false)==20);
    assert(d.period(true,false)==10 && d.period(true,true)==20);
    d.sample(&input,1,UINT32_MAX-49);
    d.sample(&input,1,UINT32_MAX-35);
    d.sample(&input,0,0);
    d.open(&input,2,4,2);
    d.sent(480*10,14,false);
    assert(!d.seq);
    d.sent(480*30,27,true);
    assert(d.seq==1 && d.last.touch && d.last.hold==50);
    assert(d.last.first==14 && d.last.end==27 && d.last.draw==25);
    assert(d.last.pixels==19200 && d.last.blocks==2);
    d.sent(9,41,true);
    assert(d.seq==1 && d.pixels==19209 && d.blocks==3);
    d.open(&input,4,2,44); d.sent(24,47,true);
    assert(!d.last.touch && d.last.draw==3 && d.last.end==0);
    d.sample(&input,1,50); d.sample(&input,2,51); d.sample(&input,0,55);
    d.open(&input,2,3,60); d.sent(10,62,true); assert(!d.last.touch);
    d.sample(&input,1,63);d.sample(&input,0,68);d.sample(&input,0,70);
    d.open(&input,3,4,73);d.sent(17,77,true);assert(!d.last.touch);
    d.sample(&input,1,80);d.sample(&input,0,90);d.open(nullptr,4,2,91);
    d.sent(1,101,false); d.cancel(); d.sent(3,113,true);
    assert(d.seq==4);
    d.open(nullptr,2,4,120);d.open(nullptr,4,8,129);d.sent(4,134,true);
    assert(d.last.from==4 && d.last.to==8 && d.last.draw==5 && !d.last.touch);
    char line[384];
    assert(d.report(line,sizeof(line),7,140));
    assert(strstr(line,"HZSC/1 SCREEN run=00000007 ") && strstr(line," seq=5 "));
    assert(!d.report(line,8,7,140));
    d.select(HzDisplay35::Base,200);
    assert(d.period(true,false)==20 && !d.boosted());
    d.select(HzDisplay35::Spi,UINT32_MAX-29999);
    assert(d.boosted() && !d.expired(29999) && d.expired(30000));
    d.select(HzDisplay35::Fast,0);
    assert(!d.expired(100000) && !d.boosted() && d.seq==0);
}
""")


if __name__ == "__main__":
    unittest.main()
