"""Exercise the real map/config loaders against an in-memory Arduino FS.

These are host tests, not a filesystem or firmware build on the device.
"""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

FS_STUB = r'''#pragma once
#include <cstdarg>
#include <cstdio>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
class File {
    std::shared_ptr<std::string> data;
    bool failRead = false;
    size_t writeLimit = (size_t)-1;
    size_t pos = 0;
public:
    File() = default;
    explicit File(std::shared_ptr<std::string> s, bool fail = false, size_t limit = (size_t)-1) : data(s), failRead(fail), writeLimit(limit) {}
    explicit operator bool() const { return bool(data); }
    int available() const { return data && !failRead && pos < data->size(); }
    int read() { return available() ? static_cast<unsigned char>((*data)[pos++]) : -1; }
    size_t size() const { return data ? data->size() : 0; }
    bool seek(size_t at) { if (!data || at > data->size()) return false; pos = at; return true; }
    size_t readBytes(char *out, size_t n) {
        size_t count = 0;
        while (count < n && available()) out[count++] = static_cast<char>(read());
        return count;
    }
    size_t read(uint8_t *out, size_t n) { return readBytes(reinterpret_cast<char *>(out), n); }
    // Arduino Stream consumes the delimiter only when it was read before maxLen.
    size_t readBytesUntil(char delimiter, char *out, size_t maxLen) {
        size_t n = 0;
        while (n < maxLen && available()) {
            int c = read();
            if (c == delimiter) break;
            out[n++] = static_cast<char>(c);
        }
        return n;
    }
    size_t printf(const char *format, ...) {
        char buf[2048];
        va_list ap;
        va_start(ap, format);
        int n = vsnprintf(buf, sizeof(buf), format, ap);
        va_end(ap);
        if (!data || n < 0 || n >= static_cast<int>(sizeof(buf))) return 0;
        size_t count = static_cast<size_t>(n) < writeLimit ? static_cast<size_t>(n) : writeLimit;
        data->append(buf, count);
        writeLimit -= count;
        return count;
    }
    void close() {}
};
namespace fs {
class FS {
public:
    std::map<std::string, std::shared_ptr<std::string>> files;
    std::set<std::string> failReads, failWriteOpen, failRename;
    std::map<std::string, size_t> writeLimits;
    std::map<std::string, int> opens, failFromOpen;
    bool exists(const char *path) { return files.count(path); }
    bool mkdir(const char *) { return true; }
    File open(const char *path, const char *mode) {
        if (mode[0] == 'w' && failWriteOpen.count(path)) return {};
        if (mode[0] == 'w') files[path] = std::make_shared<std::string>();
        auto it = files.find(path);
        int count = ++opens[path];
        auto failure = failFromOpen.find(path);
        bool fail = failReads.count(path) != 0 || (failure != failFromOpen.end() && count >= failure->second);
        return it == files.end() ? File() : File(it->second, fail, writeLimits.count(path) ? writeLimits[path] : (size_t)-1);
    }
    bool rename(const char *from, const char *to) {
        if (failRename.count(from) || !files.count(from)) return false;
        files[to] = files.at(from); files.erase(from); return true;
    }
    void seed(const char *path, const std::string &data) {
        files[path] = std::make_shared<std::string>(data);
    }
};
}
extern fs::FS PortduinoFS;
'''

HARNESS = r'''#include "PortduinoFS.h"
#include "horizon/HorizonConfig.h"
#include "horizon/HorizonFileParsing.h"
#include "horizon/HorizonMap.h"
#include <cassert>
#include <cstdint>
#include <cstring>
#include <string>
fs::FS PortduinoFS;

static void test_line_boundary() {
    // Seven data bytes fit in char[8], regardless of LF vs CRLF. An eighth
    // data byte, or a CR in the middle, is not a line terminator.
    std::string input = "1234567\r\nok\n12345678\r\nnext\n1234567\rX\nend\n";
    input += "12"; input.push_back('\0'); input += "34\n1234567\r";
    PortduinoFS.seed("/lines", input);
    File f = PortduinoFS.open("/lines", "r");
    char row[8];
    assert(HorizonFileParsing::readLine(f, row) && std::string(row) == "1234567");
    assert(HorizonFileParsing::readLine(f, row) && std::string(row) == "ok");
    assert(!HorizonFileParsing::readLine(f, row));
    assert(HorizonFileParsing::readLine(f, row) && std::string(row) == "next");
    assert(!HorizonFileParsing::readLine(f, row));
    assert(HorizonFileParsing::readLine(f, row) && std::string(row) == "end");
    assert(!HorizonFileParsing::readLine(f, row));
    assert(HorizonFileParsing::readLine(f, row) && std::string(row) == "1234567");
    assert(!f.available());
}

static void test_map() {
    // A valid row exactly fills the buffer (1023 bytes) but must not consume
    // the *next* row. The line lengths also comply with field limits.
    const std::string long_id(27, 'A');
    std::string boundary = long_id + "|0|" + std::string(128, 'N') + "|1000|1000|" +
                           std::string(96, 'S') + "|";
    assert(boundary.size() < 1023);
    boundary += std::string(1023 - boundary.size(), 'C');
    assert(boundary.size() == 1023 && boundary.size() - boundary.rfind('|') - 1 <= 768);
    std::string baked = "Bgood|0|Real|100|200|Peer|ok\r\n";
    baked += "Btype|4294967296|Wrapped type|100|200|Peer|\n";
    baked += "Bx|0|Wrapped x|4294967396|200|Peer|\n";
    baked += "Bsigned|+0|Signed|100|200|Peer|\n";
    baked += "Bspace| 0|Space|100|200|Peer|\n";
    baked += std::string(1023, 'X') + "Bghost|0|Ghost|100|200|Peer|\n";
    baked += "Bnull|0|Hidden suffix|100|200|Peer|";
    baked.push_back('\0');
    baked += "bad\n";
    baked += boundary + "\r\n"; // exactly N-1 data bytes plus CRLF
    baked += "Bafter|1|After boundary|0|1000|Maker|ok\n";
    baked += "Bhidden|0|Hidden|0|0|Maker|ok"; // final line without LF
    PortduinoFS.seed("/gmmap/pois.csv", baked);
    PortduinoFS.seed("/gmmap/my.csv", "100-1|0|Legacy|1|2|Me|a|0|1\n"
        "100-2|0|Legacy DM|1|2|Me|b|1|1|4294967295\n"
        "100-3|0|Copy|1|2|Me|c|0|1|0|300-1\n"
        "100-4|0|Wrapped peer|1|2|Me|d|1|1|4294967296\n");
    PortduinoFS.seed("/gmmap/net.csv", "200-1|0|Net|1|2|Peer|e|1\n"
        "200-2|0|Wrapped channel|1|2|Peer|f|4294967296\n");
    // A valid-looking suffix in a too-long deletion is NOT a tombstone.
    PortduinoFS.seed("/gmmap/del.csv", std::string(47, 'X') + "Bgood\nBhidden\n");
    PortduinoFS.seed("/gmmap/dm_del.csv", std::string(47, 'X') + "300-1\n300-2\n");
    GmMapStore map;
    map.loadAll();
    assert(map.baked().size() == 4);
    assert(map.find("Bgood") && map.find(long_id.c_str()) && map.find("Bafter"));
    assert(!map.find("Bhidden") && map.isTombstoned("Bhidden"));
    assert(!map.find("Btype") && !map.find("Bx") && !map.find("Bsigned"));
    assert(!map.find("Bspace") && !map.find("Bghost") && !map.find("Bnull"));
    assert(map.my().size() == 3 && map.find("100-2")->dmPeer == UINT32_MAX);
    assert(map.findBySource("300-1") && !map.directDismissed("300-1"));
    assert(map.directDismissed("300-2"));
    assert(map.net().size() == 1 && map.find("200-1"));
    assert(gmPoiAuthorNode("4294967295-1") == UINT32_MAX);
    assert(gmPoiAuthorNode("4294967296-1") == 0);
    assert(gmPoiAuthorNode("+42-1") == 0);
    map.saveMy();
    GmMapStore reloaded;
    reloaded.loadAll();
    assert(reloaded.my().size() == 3 && reloaded.findBySource("300-1"));
}

static void test_config() {
    // 159 bytes without a newline fill the buffer exactly: the next line
    // must survive, even when the reader cannot inspect an extra byte yet.
    std::string cfg = "generalCh=3\r\nmasterPin=123456\r\nuserPin=9876\r\n";
    cfg += "lockEnabled=1\r\nsilent=1\r\n";
    cfg += std::string(159, 'Z') + "silent=0\n"; // invalid suffix is not a new key
    cfg += "lockEnabled=0" + std::string(200, 'X') + "\n"; // invalid prefix is not applied
    cfg += std::string(159, 'Q') + "\n";          // exact boundary
    cfg += "callsign=" + std::string(150, 'P') + "\r\n"; // valid 159-byte row + CRLF
    cfg += "brightness=77\r\n";
    cfg += "timeoutSec=999999999999999999999999\n";
    cfg += "lockTimeoutSec=-999999999999999999999999\n";
    cfg += "vbatScale=abc\n";
    cfg += "meshNode=100000000\n"; // hex, too large for uint32
    cfg += "favorites=ffffffff,100000000,deadbeefG,0x1234,2\n";
    cfg += "poiSeq=42"; // final line without LF
    PortduinoFS.seed("/horizon.cfg", cfg);
    HorizonConfig c;
    c.load();
    assert(c.generalCh == 3 && c.checkPin("123456") && c.checkUnlockPin("9876"));
    assert(c.lockEnabled && c.silent && c.brightness == 77);
    assert(std::string(c.callsign) == std::string(39, 'P'));
    assert(c.timeoutSec == 3600 && c.lockTimeoutSec == 60 && c.vbatScale == 1000);
    assert(c.meshNode == 0 && c.poiSeq == 42);
    assert(c.favorites.size() == 3 && c.favorites[0] == UINT32_MAX &&
           c.favorites[1] == 0x1234 && c.favorites[2] == 2);

    PortduinoFS.seed("/horizon.cfg", "masterPin=1234\nlockEnabled=1\nlockTimeoutSec=600\n");
    c.load();
    assert(c.loadFailed() && c.lockEnabled && !c.checkPin("1234") && !c.checkUnlockPin("0000"));
    c.lockEnabled = true;
    assert(!c.save() && c.saveFailed());

    PortduinoFS.seed("/horizon.cfg", "walletCurrency=жетон\n");
    c.load();
    for (unsigned n : {1,21,101,121}) assert(std::string(c.currencyFor(n))=="жетон");
    for (unsigned n : {2,3,4,22,24,104}) assert(std::string(c.currencyFor(n))=="жетона");
    for (unsigned n : {0,5,11,12,13,14,20,25,111,114}) assert(std::string(c.currencyFor(n))=="жетонов");
    assert(HorizonConfig::parseCurrency("HORIZON_FORMS_V1|талер|талера|талеров",c.walletCurrency,c.currencyForms));
    assert(c.save());
    HorizonConfig reload; reload.load();
    assert(!reload.loadFailed() && std::string(reload.currencyFor(21))=="талер");
    assert(std::string(reload.currencyFor(22))=="талера" && std::string(reload.currencyFor(12))=="талеров");
    assert(HorizonConfig::parseCurrency("КР",c.walletCurrency,c.currencyForms));
    assert(std::string(c.currencyFor(5))=="КР");
    for (auto bad : {"HORIZON_FORMS_V1|x|y", "HORIZON_FORMS_V1|x|y|", "HORIZON_FORMS_V1|x|y|z|w",
                     "HORIZON_FORMS_V1|1|12345678901234567|5", "HORIZON_FORMS_V1|x|y|z\n"}) {
        assert(!HorizonConfig::parseCurrency(bad,c.walletCurrency,c.currencyForms));
    }
    // Hex bounds and numeric garbage must be platform-independent (32/64 bit).
    PortduinoFS.seed("/horizon.cfg", "meshNode=ffffffff\ngeneralCh=3oops\n"
        "brightness=-99999999999999999999999\n");
    c.load();
    assert(c.meshNode == UINT32_MAX && c.generalCh == 0 && c.brightness == 20);
    PortduinoFS.seed("/horizon.cfg", "meshNode=1234junk\n");
    c.load();
    assert(c.meshNode == 0);

    // NUL in a line rejects that whole line, but not the next real one.
    std::string with_nul = "silent=1";
    with_nul.push_back('\0');
    with_nul += "ignore\nbrightness=33\n";
    PortduinoFS.seed("/horizon.cfg", with_nul);
    c.load();
    assert(!c.silent && c.brightness == 33);

    PortduinoFS.seed("/horizon.time", "1700000000 4294967295\r\n");
    c.loadTime();
    assert(c.savedEpoch == 1700000000 && c.savedMs == UINT32_MAX);
    PortduinoFS.seed("/horizon.time", "4295967296 2\n");
    c.loadTime();
    assert(c.savedEpoch == 0 && c.savedMs == 0);
    PortduinoFS.seed("/horizon.time", "1700000000 2 trailing\n");
    c.loadTime();
    assert(c.savedEpoch == 0 && c.savedMs == 0);
}

static void test_tabs() {
    PortduinoFS.files.clear();
    PortduinoFS.seed("/gmmap/tabs.csv", "0|Ground\n3|First\n3|Duplicate\n77|Roof\n255|Top\n1|Too many\n256|Overflow\n");
    PortduinoFS.seed("/gmmap/pois.csv", "B001|0|Old|1|2|Maker|comment\n"
        "B002|1|Upper|100|200|Maker|comment|77|A1:800,200;800,800;100,800\nB004|1|Bad|1|2|Maker||0|A1:4,5\nB003|1|Bad|1|2|Maker||256\n");
    PortduinoFS.seed("/gmmap/my.csv", "10-1|0|Legacy|1|2|Me|a|0|0\n"
        "10-2|1|Missing|3|4|Me|b|0|0|0||200|A1:300,5;200,80\n");
    PortduinoFS.seed("/gmmap/net.csv", "20-1|0|Old net|1|2|Peer|a|1\n"
        "20-2|0|New net|3|4|Peer|b|1|77|A1:30,40;1,40\n");
    GmMapStore map; map.loadAll();
    assert(map.tabs().size() == 4 && map.tabs()[0].id == 0 && map.tabs()[0].name == "Ground");
    assert(map.hasTab(3) && map.hasTab(77) && map.hasTab(255) && !map.hasTab(1));
    assert(map.baked().size() == 2 && map.find("B001")->tab == 0 && map.find("B002")->tab == 77);
    const auto &shape = map.find("B002")->area;
    assert(shape.count==4 && shape.contains(250,250) && !shape.contains(50,50));
    uint16_t pixels[102] = {};
    shape.paint(pixels+1,10,10,101,101,0,0,0.1f,0xff0000);
    assert(!pixels[0] && !pixels[101] && pixels[56]==0x7800 && pixels[1]==0);
    memset(pixels,0,sizeof(pixels));
    shape.paint(pixels+1,10,10,101,101,40,35,2,0xff0000);
    assert(!pixels[0] && !pixels[101] && pixels[1]==0x7800 && pixels[100]==0x7800);
    assert(map.my().size() == 2 && map.find("10-1")->tab == 0 && map.find("10-2")->tab == 200);
    assert(map.net().size() == 2 && map.find("20-1")->tab == 0 && map.find("20-2")->tab == 77);
    char path[48]; gmMapFilePath(path, sizeof(path), 0, false);
    assert(std::string(path) == "/gmmap/map.rgb565");
    gmMapFilePath(path, sizeof(path), 77, true);
    assert(std::string(path) == "/gmmap/map77_preview.rgb565");
    map.saveMy(); map.saveNet();
    GmMapStore again; again.loadAll();
    assert(again.find("10-2")->area.count == 3 && again.find("20-2")->area.count == 3);
    assert(again.find("10-1")->tab == 0 && again.find("10-2")->tab == 200);
    assert(again.find("20-1")->tab == 0 && again.find("20-2")->tab == 77);
    PortduinoFS.seed("/gmmap/tabs.csv", "0|Map\nT1:0|\nT1:1|Station\nT1:2|Park\nT1:3|\nT1:4|Cafe\n");
    GmMapStore custom; custom.loadAll();
    assert(!custom.typeActive(0) && custom.typeActive(1));
    assert(std::string(custom.typeName(1,"Base")) == "Station");
    assert(custom.find("10-1") && custom.find("10-1")->type == 0);
    PortduinoFS.seed("/gmmap/tabs.csv", "0|Map\nT1:0|\n");
    GmMapStore incomplete; incomplete.loadAll();
    assert(incomplete.typeActive(0) && std::string(incomplete.typeName(1,"Base")) == "Base");
    PortduinoFS.files.erase("/gmmap/tabs.csv");
    GmMapStore legacy; legacy.loadAll();
    assert(legacy.tabs().size() == 1 && legacy.hasTab(0) && legacy.find("10-2")->tab == 200);
    legacy.saveMy();
    GmMapStore restored; restored.loadAll();
    assert(restored.find("10-2")->tab == 200);
}

int main() { test_line_boundary(); test_map(); test_config(); test_tabs(); }
'''


class PersistedFilesRuntime(unittest.TestCase):
    def test_real_map_and_config_loaders(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ is not installed")
        with tempfile.TemporaryDirectory(prefix="gm-persistence-") as directory:
            tmp = Path(directory)
            (tmp / "PortduinoFS.h").write_text(FS_STUB, encoding="utf-8")
            (tmp / "main.cpp").write_text(HARNESS, encoding="utf-8")
            (tmp / "util").mkdir()
            (tmp / "util" / "ILog.h").write_text(
                "#pragma once\n#define ILOG_INFO(...) ((void)0)\n#define ILOG_ERROR(...) ((void)0)\n",
                encoding="utf-8",
            )
            sources = [ROOT / "src/horizon" / name for name in
                       ("HorizonMap.cpp", "HorizonConfig.cpp", "HorizonStrings.cpp")]
            binary = tmp / "persistence-test"
            result = subprocess.run(
                [cxx, "-std=c++17", "-DARCH_PORTDUINO", "-I", str(tmp), "-I", str(ROOT / "src"),
                 *(str(p) for p in sources), str(tmp / "main.cpp"), "-o", str(binary)],
                capture_output=True, text=True,
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr)


if __name__ == "__main__":
    unittest.main()
