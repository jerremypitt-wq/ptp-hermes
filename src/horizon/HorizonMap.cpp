#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Горизонт» - точки карты: файлы /gmmap, пулы, протокол (см. docs/MAP.md).
#ifdef HORIZON_UI

#include "horizon/HorizonMap.h"
#include "horizon/HorizonFileParsing.h"
#include "util/ILog.h"
#include <stdio.h>
#include <string.h>
#include <utility>

#if defined(ARCH_PORTDUINO)
#include "PortduinoFS.h"
static fs::FS &mapFs = PortduinoFS;
#else
#include "LittleFS.h"
static fs::FS &mapFs = LittleFS;
#endif

namespace {
constexpr const char *kDir = "/gmmap";
constexpr const char *kTabsPath = "/gmmap/tabs.csv";
constexpr const char *kBakedPath = "/gmmap/pois.csv";
constexpr const char *kMyPath = "/gmmap/my.csv";
constexpr const char *kNetPath = "/gmmap/net.csv";
constexpr const char *kDelPath = "/gmmap/del.csv";
constexpr const char *kDirectDelPath = "/gmmap/dm_del.csv";

// Разбить строку по '|' (in place). Возврат: число полей, 0 = битая
// (разделителей больше, чем влезает в maxF).
size_t splitFields(char *line, char **f, size_t maxF)
{
    size_t n = 1;
    f[0] = line;
    for (char *p = line; *p && n < maxF; p++) {
        if (*p == '|') {
            *p = '\0';
            f[n++] = p + 1;
        }
    }
    if (n == maxF && strchr(f[n - 1], '|'))
        return 0;
    return n;
}

// Цифры целиком, без знака и переполнения uint32_t.
bool parseU(const char *s, uint32_t &out)
{
    return s && HorizonFileParsing::parseUnsigned(s, s + strlen(s), 10, out);
}

// mode: 0 - запечённые (7/8 полей), 1 - свои (9/10/11/12),
// 2 - принятые (8/9). Для площади после ID вкладки следует A1 с вершинами 2–6.
bool loadCsv(const char *path, std::vector<GmPoi> &out, int mode, std::vector<GmPoiRemoval> &removed)
{
    File f = mapFs.open(path, "r");
    if (!f)
        return false;
    char line[1024]; // своя строка: коммент 600 + имя/позывной + поля
    size_t want = mode == 1 ? 12 : (mode == 2 ? 9 : 8);
    size_t bad = 0;
    while (f.available()) {
        if (!HorizonFileParsing::readLine(f, line)) {
            ++bad;
            continue;
        }
        if (!line[0])
            continue;
        GmPoi p;
        if (mode && !strncmp(line, "!D2|", 4)) {
            char *fields[4];
            uint32_t scope=0, channel=0;
            if (splitFields(line, fields, 4) != 4 || !gmPoiIdOk(fields[1]) || !gmPoiAuthorNode(fields[1]) ||
                !parseU(fields[2],channel) || channel>7 || !parseU(fields[3],scope) ||
                removed.size() >= GmMapStore::kMaxRemovals) { ++bad; continue; }
            GmPoiRemoval d;
            strcpy(d.id, fields[1]);
            d.ch=uint8_t(channel);
            d.scope=scope;
            d.own=mode==1;
            removed.push_back(d);
            continue;
        }
        // Strip the optional trailer before parsing the old variable-length row.
        char *trailer = strrchr(line, '|');
        if (mode && trailer && !strcmp(trailer,"|G2")) {
            *trailer=0;
            p.groupOnly=true;
        } else if (mode && trailer && !strncmp(trailer, "|V2:", 4)) {
            char *rev=trailer+4, *editor=strchr(rev,':');
            char *scope=editor ? strchr(editor+1,':') : nullptr;
            if (!editor || !scope) { ++bad; continue; }
            *trailer=*editor=*scope=0;
            if (!parseU(rev,p.revision) || !p.revision || !parseU(editor+1,p.editor) || !p.editor ||
                !parseU(scope+1,p.scope)) { ++bad; continue; }
        }
        char *fld[13] = {nullptr};
        size_t nf = splitFields(line, fld, want + 1);
        const char *area = nf == want+1 ? fld[--nf] : nullptr;
        if (mode == 1 ? (nf < 9 || nf > 12) : (nf != want && nf != want - 1)) {
            bad++;
            continue;
        }
        uint32_t type = 0, x = 0, y = 0, shared = 1, ch = 0, peer = 0, tab = 0;
        if (!gmPoiIdOk(fld[0]) || !parseU(fld[1], type) || type > 4 || !parseU(fld[3], x) || x > 1000 ||
            !parseU(fld[4], y) || y > 1000 || strlen(fld[2]) == 0 || strlen(fld[2]) > 128 ||
            strlen(fld[5]) > 96 || strlen(fld[6]) > 768) {
            bad++;
            continue;
        }
        // sourceId проверяем той же функцией, что и id: это чужое поле из
        // файла, и мусор в нём не должен ломать поиск копии в чате.
        if (mode == 1 && (!parseU(fld[7], shared) || shared > 1 || !parseU(fld[8], ch) || ch > 7 ||
                          (nf >= 10 && !parseU(fld[9], peer)) ||
                          (nf >= 11 && *fld[10] && (!gmPoiIdOk(fld[10]) || !strcmp(fld[10], fld[0]))))) {
            bad++;
            continue;
        }
        if (mode == 2 && (!parseU(fld[7], ch) || ch > 7)) {
            bad++;
            continue;
        }
        if ((mode == 0 && nf == 8 && (!parseU(fld[7], tab) || tab > 255)) ||
            (mode == 1 && nf == 12 && (!parseU(fld[11], tab) || tab > 255)) ||
            (mode == 2 && nf == 9 && (!parseU(fld[8], tab) || tab > 255))) {
            bad++;
            continue;
        }
        p.tab = (uint8_t)tab;
        if (area && (strncmp(area, "A1:", 3) || !p.area.parse(area+3, area+strlen(area), x, y))) {
            ++bad;
            continue;
        }
        strcpy(p.id, fld[0]); // gmPoiIdOk гарантирует ≤27
        p.type = (uint8_t)type;
        p.name = fld[2];
        p.x = (uint16_t)x;
        p.y = (uint16_t)y;
        p.sender = fld[5];
        p.comment = fld[6];
        p.shared = mode == 1 ? (shared != 0) : true;
        p.ch = mode == 0 ? 0xFF : (uint8_t)ch; // у запечённых канала нет (удаление - в общий)
        p.dmPeer = mode == 1 ? peer : 0;
        if (mode == 1 && nf >= 11 && *fld[10])
            strcpy(p.sourceId, fld[10]); // проверено выше
        out.push_back(p);
    }
    f.close();
    if (bad)
        ILOG_INFO("Horizon: map %s: %u bad line(s) skipped", path, (unsigned)bad);
    return true;
}

bool saveCsv(const char *path, const std::vector<GmPoi> &v, int mode, const std::vector<GmPoiRemoval> &removed)
{
    // Never truncate a working map to store an edit. Bound RAM to one CSV row.
    const char *tmp = mode == 1 ? "/gmmap/my.tmp" : "/gmmap/net.tmp";
    File f = mapFs.open(tmp, "w");
    if (!f) return false;
    size_t expected = 0;
    bool ok = true;
    for (const GmPoi &p : v) {
        char line[1024];
        size_t n = 0;
        auto append = [&](const char *format, auto... args) {
            if (!ok) return;
            const int len = snprintf(line + n, sizeof(line) - n, format, args...);
            if (len < 0 || size_t(len) >= sizeof(line) - n) ok = false;
            else n += size_t(len);
        };
        append("%s|%u|%s|%u|%u|%s|%s", p.id, unsigned(p.type), p.name.c_str(), unsigned(p.x),
               unsigned(p.y), p.sender.c_str(), p.comment.c_str());
        if (mode == 1)
            append("|%u|%u|%u|%s", unsigned(p.shared), unsigned(p.ch), unsigned(p.dmPeer), p.sourceId);
        else
            append("|%u", unsigned(p.ch));
        if (p.tab != 0 || p.area.count) append("|%u", unsigned(p.tab));
        if (p.area.count) {
            char coordinates[52];
            if (!p.area.encode(coordinates, sizeof(coordinates), p.x, p.y)) ok = false;
            else append("|A1:%s", coordinates);
        }
        if (p.groupOnly) append("%s", "|G2");
        else if (p.revision) append("|V2:%u:%u:%u", unsigned(p.revision), unsigned(p.editor), unsigned(p.scope));
        if (!ok || f.printf("%s\n", line) != n + 1) {
            ok = false;
            break;
        }
        expected += n + 1;
    }
    for (const auto &d : removed) {
        if (!ok || (mode == 1) != d.own) continue;
        char line[64];
        const int n=snprintf(line,sizeof(line),"!D2|%s|%u|%u\n", d.id,unsigned(d.ch),unsigned(d.scope));
        if (n<=0 || size_t(n)>=sizeof(line) || f.printf("%s",line)!=size_t(n)) ok=false;
        else expected+=size_t(n);
    }
    f.close();
    if (!ok) return false;
    File check = mapFs.open(tmp, "r");
    if (!check) return false;
    ok = check.size() == expected;
    check.close();
    return ok && mapFs.rename(tmp, path);
}
} // namespace

void gmMapFilePath(char *out, size_t cap, uint8_t tab, bool preview)
{
    if (!out || !cap)
        return;
    if (tab == 0)
        snprintf(out, cap, "/gmmap/map%s.rgb565", preview ? "_preview" : "");
    else
        snprintf(out, cap, "/gmmap/map%u%s.rgb565", (unsigned)tab, preview ? "_preview" : "");
}

bool GmMapStore::hasTab(uint8_t id) const
{
    for (const GmMapTab &tab : tabs_)
        if (tab.id == id)
            return true;
    return false;
}

void GmMapStore::loadAll(void)
{
    mapFs.mkdir(kDir); // buildfs и так создаёт; страховка после вайпа
    tabs_.clear();
    // Нулевая вкладка существует всегда: старая карта и точки не пропадут,
    // даже если в повреждённом/новом манифесте забыли её объявить.
    tabs_.push_back({0, "Карта"});
    bool zeroNamed = false;
    customTypes_ = false;
    unsigned nextType = 0;
    bool validTypes = true, anyType = false;
    File tf = mapFs.open(kTabsPath, "r");
    if (tf) {
        char line[96];
        while (tf.available()) {
            if (!HorizonFileParsing::readLine(tf, line))
                continue;
            if (strncmp(line, "T1:", 3) == 0) {
                if (nextType >= HZ_POI_COUNT || line[3] != '0' + int(nextType) ||
                    line[4] != '|' || strlen(line + 5) > 48) {
                    validTypes = false;
                    continue;
                }
                for (const unsigned char *c = (const unsigned char *)(line + 5); *c; ++c)
                    if (*c < 32 || *c == 127 || *c == '|') validTypes = false;
                for (unsigned i = 0; i < nextType; ++i)
                    if (line[5] && typeNames_[i] == line + 5) validTypes = false;
                typeNames_[nextType++] = line + 5;
                anyType |= line[5] != 0;
                continue;
            }
            char *sep = strchr(line, '|');
            if (!sep || sep == line || !sep[1] || strchr(sep + 1, '|') || strlen(sep + 1) > 64)
                continue;
            *sep = '\0';
            uint32_t id = 0;
            if (!parseU(line, id) || id > 255)
                continue;
            bool validName = true;
            for (const unsigned char *c = (const unsigned char *)(sep + 1); *c; ++c)
                if (*c < 32 || *c == 127)
                    validName = false;
            if (!validName)
                continue;
            if (id == 0 && !zeroNamed) {
                tabs_[0].name = sep + 1;
                zeroNamed = true;
            } else if (id != 0 && tabs_.size() < kMaxTabs && !hasTab((uint8_t)id)) {
                tabs_.push_back({(uint8_t)id, sep + 1});
            }
        }
        tf.close();
        customTypes_ = validTypes && anyType && nextType == HZ_POI_COUNT;
    }
    baked_.clear();
    net_.clear();
    my_.clear();
    del_.clear();
    directDismissed_.clear();
    removed_.clear();
    loadCsv(kBakedPath, baked_, 0, removed_);
    loadCsv(kMyPath, my_, 1, removed_);
    loadCsv(kNetPath, net_, 2, removed_);
    File f = mapFs.open(kDelPath, "r");
    if (f) {
        char line[48];
        while (f.available()) {
            if (HorizonFileParsing::readLine(f, line) && gmPoiIdOk(line))
                del_.push_back(line);
        }
        f.close();
    }
    File dismissed = mapFs.open(kDirectDelPath, "r");
    if (dismissed) {
        char line[48];
        while (dismissed.available()) {
            if (HorizonFileParsing::readLine(dismissed, line) && gmPoiIdOk(line))
                directDismissed_.push_back(line);
        }
        dismissed.close();
    }
    loaded = true;
    ILOG_INFO("Horizon: map loaded (baked %u, net %u, my %u, del %u)", (unsigned)baked_.size(),
              (unsigned)net_.size(), (unsigned)my_.size(), (unsigned)del_.size());
}

bool GmMapStore::saveMy(void)
{
    return saveCsv(kMyPath, my_, 1, removed_);
}

bool GmMapStore::saveNet(void)
{
    return saveCsv(kNetPath, net_, 2, removed_);
}

bool GmMapStore::commitPoint(const GmPoi &value, bool own)
{
    auto &pool = own ? my_ : net_;
    for (auto &point : pool) {
        if (strcmp(point.id, value.id)) continue;
        if (point.sameContent(value) && point.revision == value.revision && point.editor == value.editor &&
            point.scope == value.scope && point.groupOnly == value.groupOnly) return true;
        GmPoi original = std::move(point);
        point = value;
        if (own ? saveMy() : saveNet()) return true;
        point = std::move(original);
        return false;
    }
    if (find(value.id) || (value.shared ? sharedCount() >= kMaxShared : privCount() >= kMaxPriv))
        return false;
    pool.push_back(value);
    if (own ? saveMy() : saveNet()) return true;
    pool.pop_back();
    return false;
}

bool GmMapStore::reserved(const char *id) const
{
    for (const auto &d : removed_) if (!strcmp(id,d.id)) return true;
    return false;
}

bool GmMapStore::retired(const char *id, uint8_t ch, uint32_t scope) const
{
    for (const auto &d : removed_)
        if (d.ch == ch && d.scope == scope && !strcmp(id,d.id)) return true;
    return false;
}

bool GmMapStore::retireGlobal(const char *id, uint8_t ch, uint32_t scope, const GmPoi *replacement)
{
    if (!gmPoiIdOk(id) || !gmPoiAuthorNode(id) || ch > 7) return false;
    if (retired(id,ch,scope)) return !replacement;
    const auto *old=find(id);
    if (removed_.size()>=kMaxRemovals || (old && (!old->isGlobal(ch) || (old->scope && old->scope!=scope))))
        return false;
    GmPoiRemoval d;
    strcpy(d.id,id);
    d.ch=ch;
    d.scope=scope;
    d.own=isMine(id);
    if (replacement && (!d.own || replacement->isGlobal(ch) || find(replacement->id))) return false;
    auto &pool=d.own ? my_ : net_;
    size_t index=0;
    while (index<pool.size() && strcmp(pool[index].id,id)) ++index;
    GmPoi original;
    if (old) {
        if (index==pool.size()) return false;
        original=std::move(pool[index]);
        if (replacement) pool[index]=*replacement;
        else pool.erase(pool.begin()+index);
    }
    removed_.push_back(d);
    if (d.own ? saveMy() : saveNet()) return true;
    removed_.pop_back();
    if (old) {
        if (replacement) pool[index]=std::move(original);
        else pool.insert(pool.begin()+index,std::move(original));
    }
    return false;
}

void GmMapStore::saveDel(void)
{
    File f = mapFs.open(kDelPath, "w");
    if (!f) {
        ILOG_ERROR("Horizon: cannot write %s", kDelPath);
        return;
    }
    for (const std::string &id : del_)
        f.printf("%s\n", id.c_str());
    f.close();
}

void GmMapStore::saveDirectDismissed(void)
{
    File f = mapFs.open(kDirectDelPath, "w");
    if (!f) {
        ILOG_ERROR("Horizon: cannot write %s", kDirectDelPath);
        return;
    }
    for (const std::string &id : directDismissed_)
        f.printf("%s\n", id.c_str());
    f.close();
}

const GmPoi *GmMapStore::findBySource(const char *sourceId) const
{
    if (!sourceId || !*sourceId)
        return nullptr;
    for (const GmPoi &p : my_) {
        if (!strcmp(p.sourceId, sourceId))
            return &p;
    }
    return nullptr;
}

bool GmMapStore::directDismissed(const char *sourceId) const
{
    if (!sourceId || !*sourceId)
        return false;
    for (const std::string &id : directDismissed_) {
        if (id == sourceId)
            return true;
    }
    return false;
}

size_t GmMapStore::sharedCount(void) const
{
    size_t n = net_.size();
    for (const GmPoi &b : baked_) {
        if (!isTombstoned(b.id))
            n++;
    }
    for (const GmPoi &m : my_) {
        if (m.shared)
            n++;
    }
    return n;
}

size_t GmMapStore::privCount(void) const
{
    size_t n = 0;
    for (const GmPoi &m : my_) {
        if (!m.shared)
            n++;
    }
    return n;
}

const GmPoi *GmMapStore::find(const char *id) const
{
    if (!id || !*id)
        return nullptr;
    for (const GmPoi &m : my_) {
        if (!strcmp(m.id, id))
            return &m;
    }
    for (const GmPoi &e : net_) {
        if (!strcmp(e.id, id))
            return &e;
    }
    for (const GmPoi &b : baked_) {
        if (!strcmp(b.id, id))
            return isTombstoned(id) ? nullptr : &b;
    }
    return nullptr;
}

bool GmPoi::isGlobal(uint8_t generalCh) const
{
    return shared && !groupOnly && ch <= 7 && ch == generalCh && !dmPeer && !sourceId[0] && gmPoiAuthorNode(id) != 0;
}

bool GmPoi::sameContent(const GmPoi &other) const
{
    return type == other.type && tab == other.tab && name == other.name && comment == other.comment &&
           x == other.x && y == other.y && area == other.area && shared == other.shared &&
           (!shared || (dmPeer == other.dmPeer && (dmPeer || ch == other.ch)));
}

GmPoi *GmMapStore::findMut(const char *id)
{
    if (!id || !*id)
        return nullptr;
    for (GmPoi &m : my_) {
        if (!strcmp(m.id, id))
            return &m;
    }
    return nullptr;
}

bool GmMapStore::isMine(const char *id) const
{
    if (!id || !*id)
        return false;
    for (const GmPoi &m : my_) {
        if (!strcmp(m.id, id))
            return true;
    }
    return false;
}

bool GmMapStore::isTombstoned(const char *id) const
{
    if (!id)
        return false;
    for (const std::string &d : del_) {
        if (d == id)
            return true;
    }
    return false;
}

bool GmMapStore::upsertNet(const GmPoi &p)
{
    for (GmPoi &e : net_) {
        if (!strcmp(e.id, p.id)) {
            e = p;
            return false;
        }
    }
    net_.push_back(p);
    return true;
}

bool GmMapStore::addMy(const GmPoi &p)
{
    if (p.shared) {
        if (sharedCount() >= kMaxShared)
            return false;
    } else if (privCount() >= kMaxPriv) {
        return false;
    }
    my_.push_back(p);
    return true;
}

bool GmMapStore::removeEverywhere(const char *id)
{
    if (!id || !*id)
        return false;
    bool gone = false;
    for (auto it = my_.begin(); it != my_.end(); ++it) {
        if (!strcmp(it->id, id)) {
            // Удаляя личную копию, запоминаем исходный ID: иначе следующая
            // такая же точка от того же автора снова всплывёт как новая.
            if (it->sourceId[0] && !directDismissed(it->sourceId)) {
                directDismissed_.push_back(it->sourceId);
                saveDirectDismissed();
            }
            my_.erase(it);
            saveMy();
            gone = true;
            break;
        }
    }
    for (auto it = net_.begin(); it != net_.end(); ++it) {
        if (!strcmp(it->id, id)) {
            net_.erase(it);
            saveNet();
            gone = true;
            break;
        }
    }
    for (const GmPoi &b : baked_) {
        if (!strcmp(b.id, id) && !isTombstoned(id)) {
            del_.push_back(id);
            saveDel();
            gone = true;
            break;
        }
    }
    return gone;
}

// ---------------- протокол ----------------

bool gmPoiLinkId(const char *text, char out[28])
{
    if (!text || !out)
        return false;
    const size_t prefix = strlen(kGmPoiLinkPrefix);
    if (strncmp(text, kGmPoiLinkPrefix, prefix))
        return false;
    const char *start = text + prefix;
    const char *end = strchr(start, '|');
    if (!end || end == start || (size_t)(end - start) >= 28 || !end[1] || strchr(end + 1, '|') ||
        strchr(end + 1, '\n') || strchr(end + 1, '\r'))
        return false;
    memcpy(out, start, (size_t)(end - start));
    out[end - start] = '\0';
    // Название длиннее лимита - ссылку всё равно принимаем: ID проверен,
    // название нужно только для строки тоста.
    return gmPoiIdOk(out);
}

size_t gmUtf8Len(const char *s)
{
    if (!s)
        return 0;
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if ((*p & 0xC0) != 0x80)
            n++;
    }
    return n;
}

void gmUtf8Trunc(char *dst, size_t dstBytes, const char *src, size_t maxChars)
{
    if (!dst || dstBytes == 0)
        return;
    if (!src)
        src = "";
    size_t chars = 0;
    size_t i = 0;
    while (src[i] && chars < maxChars) {
        unsigned char c = (unsigned char)src[i];
        size_t len = 1;
        if ((c & 0xE0) == 0xC0)
            len = 2;
        else if ((c & 0xF0) == 0xE0)
            len = 3;
        else if ((c & 0xF8) == 0xF0)
            len = 4;
        if (i + len >= dstBytes)
            break; // целиком не влезет - стоп
        size_t k = 0;
        while (k < len && src[i + k])
            k++;
        if (k < len)
            break; // хвост обрезан - стоп
        memcpy(dst + i, src + i, len);
        i += len;
        chars++;
    }
    dst[i] = '\0';
}

size_t gmChunkLen(const char *s, size_t maxBytes)
{
    size_t n = strlen(s);
    if (n <= maxBytes)
        return n;
    n = maxBytes;
    while (n > 0 && (s[n] & 0xC0) == 0x80)
        n--;
    return n;
}

void gmSanitizeField(char *s)
{
    if (!s)
        return;
    for (; *s; s++) {
        if (*s == '|' || *s == '\n' || *s == '\r')
            *s = ' ';
    }
}

uint32_t gmPoiAuthorNode(const char *id)
{
    if (!id)
        return 0;
    const char *dash = strchr(id, '-');
    if (!dash || dash == id)
        return 0;
    uint32_t node = 0;
    if (!HorizonFileParsing::parseUnsigned(id, dash, 10, node))
        return 0;
    return node;
}

bool gmPoiIdOk(const char *id)
{
    if (!id || !*id)
        return false;
    size_t n = 0;
    for (const char *p = id; *p; p++, n++) {
        char c = *p;
        bool ok =
            (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-';
        if (!ok || n >= 27)
            return false;
    }
    return true;
}

namespace {
uint32_t poiHash(const char *text, uint32_t hash=2166136261u)
{
    while (*text) hash=(hash^uint8_t(*text++))*16777619u;
    return hash;
}
uint32_t poiMix(uint32_t hash,uint32_t value)
{
    hash=(hash ^ value)*16777619u;
    return hash ^ (hash>>16);
}
}

uint32_t GmPoiSummary::bucketMask(const char *id, bool deletion)
{
    const uint32_t key=poiHash(id);
    return 1u << (deletion ? live+key%(count-live) : key%live);
}

GmPoiSummary::GmPoiSummary(const GmMapStore &store, uint8_t ch, uint32_t scope)
{
    // Content is included for imported (unversioned) records as well. A
    // checksum only reduces airtime. It is never a credential or a delete.
    for (const auto *pool : {&store.my(), &store.net()}) {
        for (const auto &p : *pool) {
            if (!p.isGlobal(ch) || (p.scope && p.scope!=scope)) continue;
            const auto key=poiHash(p.id);
            uint32_t h=poiMix(poiMix(key,p.revision),p.editor);
            h=poiMix(h,(uint32_t(p.tab)<<8)|p.type);
            h=poiMix(h,(uint32_t(p.x)<<16)|p.y);
            h=poiHash(p.name.c_str(),h);
            h=poiHash(p.comment.c_str(),poiMix(h,p.name.size()));
            for (unsigned i=0;i<p.area.count;++i)
                h=poiMix(h,(uint32_t(p.area.v[i].x)<<16)|p.area.v[i].y);
            sums[key%live]+=h|1u;
        }
    }
    for (const auto &d : store.removals()) {
        if (d.ch!=ch || d.scope!=scope) continue;
        const auto key=poiHash(d.id);
        sums[live+key%(count-live)]+=poiMix(key,0xded2u)|1u;
    }
}

void GmPoiSummary::encode(char *dst) const
{
    for (unsigned i=0;i<count;++i) snprintf(dst+8*i,9,"%08x",unsigned(sums[i]));
}

bool GmPoiSummary::difference(const char *wire, bool incomingOffer, uint32_t &mask) const
{
    if (strlen(wire)!=count*8) return false;
    mask=0;
    for (unsigned i=0;i<count;++i) {
        uint32_t other=0;
        if (!HorizonFileParsing::parseUnsigned(wire+i*8,wire+i*8+8,16,other)) return false;
        if (sums[i]!=other && (incomingOffer ? other : sums[i])) mask|=1u<<i;
    }
    return true;
}

#endif // HORIZON_UI
