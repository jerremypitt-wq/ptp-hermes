"""The two 28px contact stars must share an outline and differ at the centre."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class FavoriteIcon(unittest.TestCase):
    def test_raster(self):
        source = (ROOT / "src/horizon/HorizonIcon.cpp").read_text(encoding="utf-8")
        raster = source[source.index("namespace {"):source.index("bool rasterizeTactical")]
        code = r'''
#include "horizon/HorizonStrings.h"
#include <cmath>
#include <cassert>
using namespace HorizonStrings;
''' + raster + r'''
}
int main() {
    uint8_t off[28*28], on[28*28];
    rasterize(HorizonIcon::FavoriteOutline, off, 28);
    rasterize(HorizonIcon::FavoriteFilled, on, 28);
    assert(!off[14*28+14] && on[14*28+14]==255 && !off[0] && !on[0]);
    unsigned edge=0, fill=0;
    for(unsigned i=0;i<sizeof(off);++i) {
        assert(on[i]>=off[i]);
        edge += off[i]>128;
        fill += on[i]>off[i];
    }
    assert(edge>50 && fill>30);
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "star"
            subprocess.run(["g++", "-std=c++17", "-DARCH_PORTDUINO", "-I", str(ROOT / "src"),
                            "-x", "c++", "-", "-o", str(binary)], input=code, text=True, check=True)
            subprocess.run([binary], check=True)


if __name__ == "__main__":
    unittest.main()
