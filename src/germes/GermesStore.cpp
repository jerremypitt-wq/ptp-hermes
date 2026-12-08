#include "germes_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Гермес» - хранилище сообщений.
#ifdef GERMES_UI

#include "germes/GermesStore.h"
#include "germes/GermesStrings.h"
#include "util/ILog.h" // счётчик загрузки сообщений в лог
#include <algorithm>
#include <string.h>

#if defined(ARCH_PORTDUINO)
#include "PortduinoFS.h"
static fs::FS &msgFs = PortduinoFS;
#else
#include "LittleFS.h"
static fs::FS &msgFs = LittleFS;
#endif

namespace {
constexpr const char *kMsgPath = "/germes.msg";
constexpr const char *kDosPath = "/germes.dos"; // справочник досье (текст)
constexpr size_t kMsgTextMax = 233; // полный предел входной Meshtastic payload
constexpr size_t kMsgRecordMax = 14 + kMsgTextMax;
constexpr const char *kMsgTempPath = "/germes.msg.tmp";

bool stableDossierKey(const char *key)
{
    return key && HzDossierIdentity::validKey(key, strlen(key));
}

uint8_t rankIndexForKey(const char *key)
{
    if (!key) return 0;
    for (uint8_t i = 0; i < 4; ++i) {
        char expected[16];
        snprintf(expected, sizeof(expected), "rank.%u", (unsigned)i);
        if (!strcmp(key, expected)) return i;
    }
    return 0; // неизвестное звание не ломает каталог; UI показывает базовый уровень
}

uint8_t hermesGroupIndexForKey(const char *key)
{
    if (!key || strncmp(key, "group.hermes.", 13) != 0) return 0;
    const char *number = key + 13;
    if (!*number) return 0;
    unsigned value = 0;
    for (const char *p = number; *p; ++p) {
        if (*p < '0' || *p > '9') return 0;
        value = value * 10u + (unsigned)(*p - '0');
        if (value > 9) return 0;
    }
    return (uint8_t)value;
}

void makeLegacyDossierKeys(uint8_t rank, uint8_t group, char *rankKey, size_t rankCap,
                           char *groupKey, size_t groupCap)
{
    snprintf(rankKey, rankCap, "rank.%u", (unsigned)(rank <= 3 ? rank : 0));
    snprintf(groupKey, groupCap, "group.hermes.%u", (unsigned)(group <= 9 ? group : 0));
}

void putU16(uint8_t *b, uint16_t v)
{
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
}
void putU32(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
    b[2] = (uint8_t)(v >> 16);
    b[3] = (uint8_t)(v >> 24);
}
uint16_t getU16(const uint8_t *b)
{
    return (uint16_t)b[0] | ((uint16_t)b[1] << 8);
}
uint32_t getU32(const uint8_t *b)
{
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

// Запись лога: 'M' + len u16 (байт дальше) + from u32 + to u32 + ch u8 +
// time u32 + status u8 + текст (0..233 байт). Старые записи до 230 читаются без миграции.
size_t encodeRecord(uint8_t *hdr, const GermesMessage &m)
{
    size_t tn = m.text.size();
    if (tn > kMsgTextMax) {
        ILOG_ERROR("Germes: message record rejected (text too long: %u)", (unsigned)tn);
        return 0; // не выдавать усечённую запись за сохранённое сообщение
    }
    hdr[0] = 'M';
    putU16(hdr + 1, (uint16_t)(14 + tn));
    putU32(hdr + 3, m.from);
    putU32(hdr + 7, m.to);
    hdr[11] = m.ch;
    putU32(hdr + 12, m.time);
    // pending в файл не пишем: после перезагрузки его не резолвнуть.
    hdr[16] = (m.sendStatus == kHzSendPending) ? kHzSendUnknown : m.sendStatus;
    if (tn)
        memcpy(hdr + 17, m.text.data(), tn);
    return 17 + tn;
}
// Bounded raw iterator: distinguish EOF (by size) from a failed read.
// Preserve original bytes rather than re-encoding uncached archive records.
bool readRecord(File &f, size_t total, size_t &offset, uint8_t *record, size_t &size)
{
    if (offset > total || total - offset < 3 || f.read(record, 3) != 3 || record[0] != 'M')
        return false;
    const size_t len = getU16(record + 1);
    if (len < 14 || len > kMsgRecordMax || len > total - offset - 3 ||
        f.read(record + 3, len) != len)
        return false;
    size = len + 3;
    offset += size;
    return true;
}
} // namespace

void GermesStore::setMyNode(uint32_t n)
{
    uint32_t prev = myNode;
    myNode = n;
    // История грузится раньше, чем известен свой номер: переразметить.
    for (uint8_t i = 0; i < kMaxChannels; i++) {
        for (auto &m : chanConvos[i].messages)
            m.outgoing = (m.from == n);
    }
    for (auto &c : dms) {
        for (auto &m : c.messages)
            m.outgoing = (m.from == n);
    }
    if (n == 0 || prev == n)
        return;
    // Свои исходящие, попавшие в «чат с собой», пока номер не был известен
    // (восстановление истории при myNode==0 кладёт их с peer = from), -
    // разложить по настоящим собеседникам. Непрочитанные у себя - всегда
    // ложные (чужие входящие туда попасть не могли), счётчик сбрасываем.
    size_t selfIdx = dms.size();
    for (size_t i = 0; i < dms.size(); i++) {
        if (!dms[i].isChannel && dms[i].peer == n) {
            selfIdx = i;
            break;
        }
    }
    if (selfIdx >= dms.size())
        return;
    GermesConvo self = dms[selfIdx];
    dms.erase(dms.begin() + selfIdx);
    for (auto &m : self.messages) {
        uint32_t peer = (m.from == n) ? m.to : m.from;
        if (peer == n || peer == 0 || peer == 0xFFFFFFFFu)
            continue; // настоящий self→self: показывать негде и некому
        GermesConvo &c = dmConvo(peer);
        // Вставка по времени: свои и чужие в файле идут вперемешку.
        auto &v = c.messages;
        size_t pos = v.size();
        while (pos > 0 && v[pos - 1].time > m.time)
            pos--;
        v.insert(v.begin() + pos, m); // outgoing уже переразмечен выше
        while (c.messages.size() > kMaxPerConvo)
            c.messages.erase(c.messages.begin());
        if (m.time > c.lastActivity)
            c.lastActivity = m.time;
        c.rev++;
    }
    dmRev++;
}

GermesConvo &GermesStore::channelConvo(uint8_t ch)
{
    if (ch >= kMaxChannels)
        ch = 0;
    GermesConvo &c = chanConvos[ch];
    c.isChannel = true;
    c.ch = ch;
    return c;
}

const GermesConvo *GermesStore::findChannelConvo(uint8_t ch) const
{
    if (ch >= kMaxChannels)
        return nullptr;
    return &chanConvos[ch];
}

GermesConvo &GermesStore::dmConvo(uint32_t peer)
{
    for (auto &c : dms) {
        if (!c.isChannel && c.peer == peer)
            return c;
    }
    if (dms.size() >= kMaxDmConvos) {
        size_t victim = 0;
        for (size_t i = 1; i < dms.size(); ++i) {
            const bool read = dms[i].unread == 0, victimRead = dms[victim].unread == 0;
            if ((read && !victimRead) || (read == victimRead && dms[i].lastActivity < dms[victim].lastActivity))
                victim = i;
        }
        if (dms[victim].unread) dmUnreadIncomplete_ = true;
        dms.erase(dms.begin() + victim); // disk archive is independent of this cache
    }
    GermesConvo c;
    c.peer = peer;
    dms.push_back(c);
    return dms.back();
}

const GermesConvo *GermesStore::findDmConvo(uint32_t peer) const
{
    for (auto &c : dms) {
        if (!c.isChannel && c.peer == peer)
            return &c;
    }
    return nullptr;
}

GermesConvo &GermesStore::addMessage(uint32_t from, uint32_t to, uint8_t ch, uint32_t time, const char *text,
                                       bool countUnread, uint8_t sendStatus, uint32_t reqId, bool persist, size_t archiveOffset)
{
    bool isBroadcast = (to == 0xFFFFFFFFu);
    GermesConvo *c = nullptr;
    if (isBroadcast) {
        c = &channelConvo(ch);
    } else {
        uint32_t peer = (from == myNode) ? to : from;
        c = &dmConvo(peer);
    }
    // Дедуп переигрываний: точное совпадение уже есть в диалоге (свой лог
    // грузится первым, следом - восстановление штатного /messages, плюс
    // журнал может переиграться повторно на переподключении). Сверяем со
    // ВСЕМ диалогом, а не с последним: иначе повторный реплей блока
    // ложится второй/третьей копией целиком (первое сообщение блока
    // никогда не равно последнему в диалоге).
    // Живые добавления (persist) не дедуплицируем: повторный текст
    // в ту же секунду - нормальное сообщение.
    if (!persist && !c->messages.empty()) {
        for (auto &em : c->messages) {
            if (em.from == from && em.to == to && em.ch == ch && em.time == time &&
                em.text == (text ? text : "")) {
                // Persisted duplicates still have distinct archive positions.
                // Do not collapse them: their delivery statuses can differ.
                if (archiveOffset != (size_t)-1 && em.archiveOffset != archiveOffset)
                    continue;
                return *c;
            }
        }
    }
    GermesMessage m;
    m.from = from;
    m.to = to;
    m.ch = ch;
    m.time = time;
    m.text = text ? text : "";
    m.outgoing = (from == myNode);
    m.sendStatus = sendStatus;
    m.reqId = reqId;
    m.archiveOffset = archiveOffset;
    if (persist) {
        c->messages.push_back(m); // живой путь: время всегда новее, порядок свой
    } else {
        // Реплей: вставка по времени (свой лог и журнал идут вперемешку,
        // иначе вытесненные обрезкой старые сообщения встанут в конец).
        auto &v = c->messages;
        size_t pos = v.size();
        while (pos > 0 && v[pos - 1].time > m.time)
            pos--;
        v.insert(v.begin() + pos, m);
    }
    while (c->messages.size() > kMaxPerConvo)
        c->messages.erase(c->messages.begin());
    if (time > c->lastActivity)
        c->lastActivity = time;
    if (countUnread && !m.outgoing)
        c->unread++;
    c->rev++;
    if (!isBroadcast)
        dmRev++;
    if (persist)
        saveMessage(c->messages.back());
    return *c;
}

bool GermesStore::markTextDelivered(uint32_t reqId, bool ok)
{
    if (reqId == 0)
        return false;
    auto sweep = [reqId, ok](GermesConvo &c) {
        for (auto &m : c.messages) {
            if (m.outgoing && m.reqId == reqId && m.sendStatus == kHzSendPending) {
                m.sendStatus = ok ? kHzSendOk : kHzSendFailed;
                m.reqId = 0;
                c.rev++;
                return true;
            }
        }
        return false;
    };
    bool hit = false, hitDm = false;
    for (uint8_t i = 0; i < kMaxChannels && !hit; i++)
        hit = sweep(chanConvos[i]);
    for (auto &c : dms) {
        if (hit)
            break;
        if (sweep(c)) {
            hit = true;
            hitDm = true;
        }
    }
    if (hit) {
        if (hitDm)
            dmRev++;
        // Перезапись архива - тяжёлая (весь файл), не делать на
        // пакетном пути: View подберёт флаг в pollTools не чаще раза в 10 с.
        setRewritePending();
    }
    return hit;
}

const GermesMessage *GermesStore::findTextByReq(uint32_t reqId) const
{
    if (reqId == 0)
        return nullptr;
    for (uint8_t i = 0; i < kMaxChannels; i++) {
        for (auto &m : chanConvos[i].messages) {
            if (m.reqId == reqId)
                return &m;
        }
    }
    for (auto &c : dms) {
        for (auto &m : c.messages) {
            if (m.reqId == reqId)
                return &m;
        }
    }
    return nullptr;
}

bool GermesStore::saveMessage(GermesMessage &m)
{
    if (messageWritesBlocked)
        return false;
    uint8_t record[3 + kMsgRecordMax];
    const size_t size = encodeRecord(record, m);
    if (!size) {
        messageSaveFailure = true;
        return false;
    }
    File f = msgFs.open(kMsgPath, "a");
    const size_t offset = f ? f.size() : 0;
    const bool ok = f && f.write(record, size) == size;
    if (ok) m.archiveOffset = offset;
    if (f) f.close();
    if (!ok) {
        // A partial append may have left an invalid tail. Never append behind
        // it or compact it away from the limited RAM cache.
        messageSaveFailure = messageWritesBlocked = true;
        ILOG_ERROR("Germes: message append failed; history writes blocked");
    }
    return ok;
}

void GermesStore::loadMessages(void)
{
    loadHistory(false, 0);
}

bool GermesStore::loadDmHistory(uint32_t peer)
{
    // Existing cache may contain unsaved/pending messages: do not replace it.
    if (findDmConvo(peer))
        return true;
    if (!myNode || !peer || peer == myNode)
        return false;
    return loadHistory(true, peer);
}

bool GermesStore::loadHistory(bool onlyPeer, uint32_t peer)
{
    File f = msgFs.open(kMsgPath, "r");
    if (!f) {
        if (msgFs.exists(kMsgPath)) {
            messageSaveFailure = messageWritesBlocked = true;
            return false;
        }
        return true;
    }
    const size_t total = f.size();
    size_t offset = 0;
    uint8_t record[3 + kMsgRecordMax];
    bool ok = true;
    while (offset < total) {
        const size_t position = offset;
        size_t size = 0;
        if (!readRecord(f, total, offset, record, size)) {
            ok = false;
            break;
        }
        const uint32_t from = getU32(record + 3), to = getU32(record + 7);
        if (onlyPeer && (to == 0xffffffffu || (from == myNode ? to : from) != peer))
            continue;
        uint8_t status = record[16];
        if (status > kHzSendUnknown || status == kHzSendPending)
            status = kHzSendUnknown;
        char text[kMsgTextMax + 1];
        const size_t length = size - 17;
        memcpy(text, record + 17, length);
        text[length] = '\0';
        addMessage(from, to, record[11], getU32(record + 12), text, false, status, 0, false, position);
    }
    f.close();
    if (!ok) {
        messageSaveFailure = messageWritesBlocked = true;
        ILOG_ERROR("Germes: history read failed; original retained, writes blocked");
    }
    return ok;
}

bool GermesStore::rewriteMessages(void)
{
    return rewriteArchive(HistoryFilter::KeepAll, 0);
}

bool GermesStore::rewriteArchive(HistoryFilter filter, uint32_t key)
{
    if (messageWritesBlocked)
        return false;
    auto fail = [this]() {
        messageSaveFailure = true;
        ILOG_ERROR("Germes: archive rewrite failed; original retained");
        return false;
    };
    // The archive, NOT the bounded UI cache, is the source of truth.
    // Keep only a mapping for cached records; disk records stream
    // through a 250-byte buffer. No whole-archive allocation.
    struct Cached { GermesMessage *message; size_t newOffset; };
    std::vector<Cached> cached;
    for (auto &c : chanConvos)
        for (auto &m : c.messages) cached.push_back({&m, (size_t)-1});
    for (auto &c : dms)
        for (auto &m : c.messages) cached.push_back({&m, (size_t)-1});
    std::stable_sort(cached.begin(), cached.end(), [](const Cached &a, const Cached &b) {
        return a.message->archiveOffset < b.message->archiveOffset;
    });
    auto keep = [&](uint32_t from, uint32_t to, uint8_t channel) {
        const bool dm = to != 0xffffffffu;
        if (filter == HistoryFilter::DropAllDms) return !dm;
        if (filter == HistoryFilter::DropChannel) return dm || channel != key;
        if (filter == HistoryFilter::DropDm)
            return !dm || (from == myNode ? to : from) != key;
        return true;
    };
    // Re-run the same streaming transform for readback verification. Source
    // and RAM must not be mutated concurrently (same UI task as before).
    auto visit = [&](auto emit) {
        File source = msgFs.open(kMsgPath, "r");
        if (!source && msgFs.exists(kMsgPath)) {
            messageWritesBlocked = true;
            return false;
        }
        size_t offset = 0, outputOffset = 0;
        const size_t total = source ? source.size() : 0;
        uint8_t record[3 + kMsgRecordMax];
        while (offset < total) {
            const size_t position = offset;
            size_t size = 0;
            if (!readRecord(source, total, offset, record, size)) {
                messageWritesBlocked = true;
                source.close();
                return false;
            }
            if (!keep(getU32(record + 3), getU32(record + 7), record[11])) continue;
            auto entry = std::lower_bound(cached.begin(), cached.end(), position,
                [](const Cached &item, size_t value) { return item.message->archiveOffset < value; });
            if (entry != cached.end() && entry->message->archiveOffset == position) {
                // Offset distinguishes identical messages sent in one second.
                const auto status = entry->message->sendStatus;
                record[16] = status == kHzSendPending ? kHzSendUnknown : status;
                entry->newOffset = outputOffset;
            }
            if (!emit(record, size)) { source.close(); return false; }
            outputOffset += size;
        }
        if (source) source.close();
        for (auto &entry : cached) {
            const auto &m = *entry.message;
            if (m.archiveOffset != (size_t)-1 || !keep(m.from, m.to, m.ch)) continue;
            const size_t size = encodeRecord(record, m);
            if (!size || !emit(record, size)) return false;
            entry.newOffset = outputOffset;
            outputOffset += size;
        }
        return true;
    };
    File f = msgFs.open(kMsgTempPath, "w");
    if (!f) return fail();
    size_t expectedSize = 0;
    bool ok = visit([&](const uint8_t *record, size_t size) {
        if (f.write(record, size) != size) return false;
        expectedSize += size;
        return true;
    });
    f.close();
    if (!ok) return fail();
    f = msgFs.open(kMsgTempPath, "r");
    if (!f) return fail();
    uint8_t actual[3 + kMsgRecordMax];
    ok = f.size() == expectedSize && visit([&](const uint8_t *record, size_t size) {
        return f.read(actual, size) == size && memcmp(record, actual, size) == 0;
    });
    f.close();
    if (!ok || !msgFs.rename(kMsgTempPath, kMsgPath)) return fail();
    // Publish new positions only AFTER commit; failed replacement must not
    // attach later ACKs to positions in an uncommitted temporary file.
    for (auto &entry : cached) entry.message->archiveOffset = entry.newOffset;
    return true;
}

std::vector<const GermesConvo *> GermesStore::dmList(void) const
{
    std::vector<const GermesConvo *> out;
    for (auto &c : dms) {
        // Чат с самим собой не показываем никогда (остаток восстановления
        // истории до setMyNode; содержимое разбирает сам setMyNode).
        if (!c.messages.empty() && c.peer != myNode)
            out.push_back(&c);
    }
    std::sort(out.begin(), out.end(),
              [](const GermesConvo *a, const GermesConvo *b) { return a->lastActivity > b->lastActivity; });
    return out;
}

void GermesStore::upsertDossier(uint32_t node, const char *callsign, uint8_t rank, uint8_t group, uint32_t now)
{
    if (!node || !callsign || !*callsign)
        return;
    GermesDossierInfo &d = dossierDir[node];
    GermesStrings::copyUtf8(d.callsign, sizeof(d.callsign), callsign);
    d.rank = rank <= 3 ? rank : 0;
    d.group = group <= 9 ? group : 0;
    makeLegacyDossierKeys(d.rank, d.group, d.rankId, sizeof(d.rankId), d.groupId, sizeof(d.groupId));
    d.hasStableKeys = true;
    d.updated = now;
    while (dossierDir.size() > kMaxDossierDir) {
        auto victim = dossierDir.begin();
        for (auto it = dossierDir.begin(); it != dossierDir.end(); ++it) {
            if (it->second.updated < victim->second.updated)
                victim = it;
        }
        if (victim->first == node) break;
        dossierDir.erase(victim);
    }
    saveDossier();
}

void GermesStore::upsertDossierStable(uint32_t node, const char *callsign, const char *rankId,
                                      const char *groupId, uint32_t now)
{
    if (!node || !callsign || !*callsign || !stableDossierKey(rankId) || !stableDossierKey(groupId))
        return;
    GermesDossierInfo &d = dossierDir[node];
    GermesStrings::copyUtf8(d.callsign, sizeof(d.callsign), callsign);
    strncpy(d.rankId, rankId, sizeof(d.rankId) - 1);
    d.rankId[sizeof(d.rankId) - 1] = '\0';
    strncpy(d.groupId, groupId, sizeof(d.groupId) - 1);
    d.groupId[sizeof(d.groupId) - 1] = '\0';
    d.hasStableKeys = true;
    d.rank = rankIndexForKey(d.rankId);
    d.group = hermesGroupIndexForKey(d.groupId); // unknown group deliberately maps to neutral index
    d.updated = now;
    while (dossierDir.size() > kMaxDossierDir) {
        auto victim = dossierDir.begin();
        for (auto it = dossierDir.begin(); it != dossierDir.end(); ++it) {
            if (it->second.updated < victim->second.updated)
                victim = it;
        }
        if (victim->first == node) break;
        dossierDir.erase(victim);
    }
    saveDossier();
}

void GermesStore::saveDossier(void)
{
    File f = msgFs.open(kDosPath, "w");
    if (!f) return;
    char line[256];
    for (auto &kv : dossierDir) {
        const GermesDossierInfo &d = kv.second;
        if (!d.callsign[0]) continue;
        char cs[sizeof(d.callsign)];
        strncpy(cs, d.callsign, sizeof(cs) - 1);
        cs[sizeof(cs) - 1] = '\0';
        for (char *p = cs; *p; ++p) if (*p == '\r' || *p == '\n') *p = '?';
        char rk[sizeof(d.rankId)], gk[sizeof(d.groupId)];
        if (d.hasStableKeys && stableDossierKey(d.rankId) && stableDossierKey(d.groupId)) {
            strncpy(rk, d.rankId, sizeof(rk) - 1); rk[sizeof(rk) - 1] = '\0';
            strncpy(gk, d.groupId, sizeof(gk) - 1); gk[sizeof(gk) - 1] = '\0';
        } else {
            makeLegacyDossierKeys(d.rank, d.group, rk, sizeof(rk), gk, sizeof(gk));
        }
        int n = snprintf(line, sizeof(line), "v2 %08x %u %u %u %s %s %s\n",
                         (unsigned)kv.first, (unsigned)d.rank, (unsigned)d.group,
                         (unsigned)d.updated, rk, gk, cs);
        if (n > 0 && (size_t)n < sizeof(line)) f.write((const uint8_t *)line, (size_t)n);
    }
    f.close();
}

void GermesStore::loadDossier(void)
{
    File f = msgFs.open(kDosPath, "r");
    if (!f) return;
    char line[256];
    while (f.available() && dossierDir.size() < kMaxDossierDir) {
        size_t n = f.readBytesUntil('\n', line, sizeof(line) - 1);
        line[n] = '\0';
        unsigned long node = 0, rank = 0, group = 0, upd = 0;
        char cs[40] = "";
        char rankKey[64] = "", groupKey[64] = "";
        if (!strncmp(line, "v2 ", 3)) {
            if (sscanf(line, "v2 %lx %lu %lu %lu %63s %63s %39[^\n]",
                       &node, &rank, &group, &upd, rankKey, groupKey, cs) != 7 ||
                !node || !cs[0] || !stableDossierKey(rankKey) || !stableDossierKey(groupKey))
                continue;
            GermesDossierInfo &d = dossierDir[(uint32_t)node];
            GermesStrings::copyUtf8(d.callsign, sizeof(d.callsign), cs);
            strncpy(d.rankId, rankKey, sizeof(d.rankId) - 1); d.rankId[sizeof(d.rankId) - 1] = '\0';
            strncpy(d.groupId, groupKey, sizeof(d.groupId) - 1); d.groupId[sizeof(d.groupId) - 1] = '\0';
            d.hasStableKeys = true;
            d.rank = rankIndexForKey(d.rankId);
            d.group = hermesGroupIndexForKey(d.groupId);
            d.updated = (uint32_t)upd;
        } else {
            if (sscanf(line, "%lx %lu %lu %lu %39[^\n]", &node, &rank, &group, &upd, cs) != 5 ||
                !node || !cs[0] || rank > 3 || group > 9)
                continue;
            GermesDossierInfo &d = dossierDir[(uint32_t)node];
            GermesStrings::copyUtf8(d.callsign, sizeof(d.callsign), cs);
            d.rank = (uint8_t)rank; d.group = (uint8_t)group; d.updated = (uint32_t)upd;
            makeLegacyDossierKeys(d.rank, d.group, d.rankId, sizeof(d.rankId), d.groupId, sizeof(d.groupId));
            d.hasStableKeys = true;
        }
    }
    f.close();
}

const GermesDossierInfo *GermesStore::findDossier(uint32_t node) const
{
    auto it = dossierDir.find(node);
    return it != dossierDir.end() ? &it->second : nullptr;
}

void GermesStore::markRead(GermesConvo &c)
{
    c.unread = 0;
}

bool GermesStore::clearConvo(GermesConvo &c)
{
    if (!rewriteArchive(c.isChannel ? HistoryFilter::DropChannel : HistoryFilter::DropDm,
                        c.isChannel ? c.ch : c.peer))
        return false;
    c.messages.clear();
    c.unread = 0;
    c.rev++;
    if (!c.isChannel) dmRev++;
    return true;
}

bool GermesStore::clearAllDms(void)
{
    if (!rewriteArchive(HistoryFilter::DropAllDms, 0)) return false;
    dms.clear();
    dmUnreadIncomplete_ = false;
    dmRev++;
    return true;
}

uint32_t GermesStore::maxDmTime(void) const
{
    uint32_t m = 0;
    for (auto &c : dms) {
        if (c.lastActivity > m)
            m = c.lastActivity;
    }
    return m;
}

void GermesStore::clearAll(void)
{
    dms.clear();
    dmUnreadIncomplete_ = false;
    dmRev++;
    for (uint8_t i = 0; i < kMaxChannels; i++) {
        chanConvos[i].messages.clear();
        chanConvos[i].unread = 0;
        chanConvos[i].rev++;
    }
    msgFs.remove(kMsgPath);
}

void GermesStore::clearDossiers(void)
{
    dossierDir.clear();
    saveDossier(); // перезаписать файл пустым
}

uint32_t GermesStore::unreadTotal(void) const
{
    return unreadChannels() + unreadDms();
}

uint32_t GermesStore::unreadChannels(void) const
{
    uint32_t n = 0;
    for (uint8_t i = 0; i < kMaxChannels; i++)
        n += chanConvos[i].unread;
    return n;
}

uint32_t GermesStore::unreadDms(void) const
{
    uint32_t n = 0;
    for (auto &c : dms) {
        if (c.peer == myNode)
            continue; // чат с собой не считаем (см. dmList)
        n += c.unread;
    }
    return n;
}

#endif // GERMES_UI
