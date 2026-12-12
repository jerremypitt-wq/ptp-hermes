"""Compile the production keyboard methods in a minimal LVGL display."""
from pathlib import Path
import sys

source = (Path(__file__).resolve().parents[2] / "src/horizon/HorizonUI.cpp").read_text()
maps = source[source.index("const char *const kKbdEn[]"):source.index("} // namespace", source.index("const char *kbdLongAlt"))]
methods = source[source.index("void HorizonUI::kbdSetLayout"):source.index("// ---------------- охранник сна")]
Path(sys.argv[1]).write_text(r"""
#include <lvgl.h>
#include <cassert>
#include <cstdlib>
uint32_t nowMs(){return 0;}
constexpr unsigned kKbdDoubleTapMs=350;
#include <cstring>
#include <cstdio>
#include <utility>
#include <initializer_list>
namespace HorizonBoard {
struct Metrics { bool compact; };
Metrics ui() { return {true}; }
}
namespace HorizonTheme {
void styleButton(lv_obj_t *, bool) {}
const lv_font_t *fontSmall(){return LV_FONT_DEFAULT;}
const lv_font_t *fontNormal(){return LV_FONT_DEFAULT;}
}
struct HorizonUI {
 enum class Screen {WALLET_SEND, MAP_FORM, CHAT};
 Screen current=Screen::WALLET_SEND;
 lv_obj_t *kbd, *kbdTarget, *walletAmount;
 bool kbdShift=false, kbdCaps=false, kbdSuppressClick=false, hidden=false;
 uint8_t kbdLayout=0, kbdPrevAlpha=0;
 uint32_t kbdAaLastMs=0;
 void kbdSetLayout(uint8_t);
 void kbdPress(const char *);
 void kbdHide(){hidden=true;}
 static void cbKbd(lv_event_t *);
 static void cbKbdLong(lv_event_t *);
};
""" + maps + methods + r"""
int main(){
 lv_init();
 auto display=lv_display_create(800,800);
 HorizonUI ui;
 ui.kbd=lv_obj_create(lv_screen_active());
 ui.walletAmount=ui.kbdTarget=lv_textarea_create(lv_screen_active());
 lv_textarea_set_accepted_chars(ui.walletAmount,"0123456789");
 lv_textarea_set_max_length(ui.walletAmount,19);
 lv_obj_set_style_pad_all(ui.kbd,3,0);
 lv_obj_set_style_pad_gap(ui.kbd,3,0);
 lv_obj_set_style_border_width(ui.kbd,2,0);
 lv_obj_set_style_border_side(ui.kbd,LV_BORDER_SIDE_TOP,0);
 for(auto size : {std::pair<int,int>{320,190},{480,150},{800,200},{480,200}}){
  lv_obj_set_size(ui.kbd,size.first,size.second);
  lv_textarea_set_text(ui.walletAmount,"");
  ui.hidden=false;
  ui.kbdSetLayout(2);
  lv_obj_update_layout(ui.kbd);
  assert(lv_obj_get_child_count(ui.kbd)==12);
  lv_area_t a[12], bounds;
  lv_obj_get_content_coords(ui.kbd,&bounds);
  for(int i=0;i<12;i++){
   auto b=lv_obj_get_child(ui.kbd,i);
   lv_obj_get_coords(b,&a[i]);
   assert(a[i].x1>=bounds.x1 && a[i].x2<=bounds.x2 && a[i].y1>=bounds.y1 && a[i].y2<=bounds.y2);
   assert(lv_obj_get_width(b)>90 && lv_obj_get_height(b)>30);
   assert(abs(lv_area_get_width(a+i)-lv_area_get_width(a))<=1);
   assert(abs(lv_area_get_height(a+i)-lv_area_get_height(a))<=1);
   if(i%3) assert(a[i].x1==a[i-1].x2+4);
   if(i>=3) assert(a[i].y1==a[i-3].y2+4);
   if(i==9) assert(!strcmp(lv_label_get_text(lv_obj_get_child(b,0)),"<"));
  }
  for(int i: {0,1,2,3,4,5,6,7,8,10,9,10,11})
   lv_obj_send_event(lv_obj_get_child(ui.kbd,i),LV_EVENT_CLICKED,nullptr);
  assert(ui.hidden && !strcmp(lv_textarea_get_text(ui.walletAmount),"1234567890"));
  printf("%dx%d: %dx%d\n",size.first,size.second,lv_area_get_width(a),lv_area_get_height(a));
  ui.kbdTarget=nullptr;
  ui.kbdSetLayout(0);
  lv_obj_update_layout(ui.kbd);
  assert(lv_obj_get_child_count(ui.kbd)>12);
  ui.kbdTarget=ui.walletAmount;
 }
 lv_display_delete(display);
 lv_deinit();
}
""")
