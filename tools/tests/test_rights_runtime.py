"""Run firmware HZSC/1 rank writes against a failing configuration store."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class RightsTest(unittest.TestCase):
    def test_rights_write_failure(self):
        src = (Path(__file__).resolve().parents[2] / "src/horizon/HorizonUsbService.cpp").read_text(encoding="utf-8")
        code = src[src.index("bool parseRankMasks("):src.index("void applyProfileSettings(")]
        with tempfile.TemporaryDirectory() as td:
            main = Path(td) / "rights.cpp"
            main.write_text(STUB + code + CHECKS, encoding="utf-8")
            exe = Path(td) / "rights.exe"
            subprocess.run([shutil.which("g++") or "clang++", "-std=c++17", "-Wall", "-Wextra",
                            "-Werror", str(main), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


STUB = r"""
#include <cassert>
#include <cstdint>
#include <cstring>
#include <string>
namespace HorizonStrings { constexpr int kRankCount = 4; }
struct HorizonConfig {
    static constexpr unsigned kKnownRankPermissions = 15;
    uint8_t rankPermissions[4] = {1,2,4,8};
    bool ok = false;
    int writes = 0;
    bool save(){ ++writes; return ok; }
    static HorizonConfig& instance(){ static HorizonConfig c; return c; }
};
std::string status;
void writeLine(const char *s){ status = s; }
"""

CHECKS = r"""
int main() {
    auto &config = HorizonConfig::instance();
    const uint8_t before[] = {1,2,4,8}, after[] = {0,0,3,15};
    for (auto invalid : {"", "0", "0,0,3,", "0,0,,15", "0,0,3,16", "0,0,3,15x",
                         "0,0,3,15,0", "-1,0,0,0", "4294967296,0,0,0", "1.5,0,0,0"}) {
        applyRankMasks(invalid);
        assert(status=="HZSC/1 RIGHTS ERROR\n" && config.writes==0);
        assert(!memcmp(before, config.rankPermissions, 4));
    }
    applyRankMasks("0,0,3,15");
    assert(status=="HZSC/1 RIGHTS SAVE_ERROR\n" && config.writes==1);
    assert(!memcmp(before, config.rankPermissions, 4));
    config.ok=true;
    applyRankMasks("0,0,3,15");
    assert(status=="HZSC/1 RIGHTS OK\n" && config.writes==2);
    assert(!memcmp(after, config.rankPermissions, 4));
    const char *profile="0,0,3,15 1 credits";
    uint8_t masks[4]{};
    assert(parseRankMasks(profile, masks) && !strcmp(profile, " 1 credits") && !memcmp(masks,after,4));
}
"""
if __name__ == "__main__":
    unittest.main()
