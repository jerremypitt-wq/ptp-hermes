from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[2]
CODE=r'''
#include "horizon/HorizonBacklight.h"
#include <cassert>
int main(){
#ifdef HORIZON_STC_PWM_DIMMING
 static_assert(!horizonQuietBacklight());
#elif defined(HORIZON_PANEL_50)
 static_assert(horizonQuietBacklight());
#else
 static_assert(!horizonQuietBacklight());
#endif
 for(unsigned p=0;p<65536;++p){
  assert(horizonDim565(p,255)==p);assert(horizonDim565(p,0)==0);
  for(unsigned level=1;level<256;level+=17){
   auto dim=horizonDim565(p,level);
   assert((dim>>11)<=(p>>11));assert(((dim>>5)&63)<=((p>>5)&63));assert((dim&31)<=(p&31));
   uint8_t le[4]={42,uint8_t(p),uint8_t(p>>8),43};
   uint8_t be[4]={42,uint8_t(p>>8),uint8_t(p),43};
   horizonDimPixels(le+1,1,level,false);horizonDimPixels(be+1,1,level,true);
   assert((le[1]|(le[2]<<8))==dim);assert((be[2]|(be[1]<<8))==dim);
   assert(le[0]==42&&le[3]==43&&be[0]==42&&be[3]==43);
  }
 }
}
'''
class QuietBacklight(unittest.TestCase):
 def test_rgb565_all_pixels_and_panel_scope(self):
  with tempfile.TemporaryDirectory() as d:
   p=Path(d);cpp=p/'main.cpp';cpp.write_text(CODE)
   for panel,legacy in [('35',False),('50',False),('70',False),('50',True)]:
    flags=['-DHORIZON_PANEL_'+panel]+(['-DHORIZON_STC_PWM_DIMMING'] if legacy else [])
    subprocess.run(['g++','-std=c++17','-O2','-Wall','-Wextra','-Werror',*flags,'-I',str(ROOT/'src'),str(cpp),'-o',str(p/'dim')],check=True)
    subprocess.run([str(p/'dim')],check=True)
if __name__=='__main__':unittest.main()
