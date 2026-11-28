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
constexpr size_t kMsgCompactSize = 96 * 1024; // больше - пережимать файл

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
void writeRecord(File &f, const GermesMessage &m)
{
    size_t tn = m.text.size();
    if (tn > kMsgTextMax) {
        ILOG_ERROR("Germes: message record rejected (text too long: %u)", (unsigned)tn);
        return; // не выдавать усечённую запись за сохранённое сообщение
    }
    uint8_t hdr[17];
    hdr[0] = 'M';
    putU16(hdr + 1, (uint16_t)(14 + tn));
    putU32(hdr + 3, m.from);
    putU32(hdr + 7, m.to);
    hdr[11] = m.ch;
    putU32(hdr + 12, m.time);
    // pending в файл не пишем: после перезагрузки его не резолвнуть.
    hdr[16] = (m.sendStatus == kHzSendPending) ? kHzSendOk : m.sendStatus;
    f.write(hdr, sizeof(hdr));
    if (tn > 0)
        f.write((const uint8_t *)m.text.data(), tn);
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
    GermesConvo c;
    c.isChannel = false;
    c.peer = peer;
    dms.push_back(c);
    // Чистим старые прочитанные лички, чтобы не раздувать ОЗУ
    while (dms.size() > kMaxDmConvos) {
        size_t victim = dms.size();
        uint32_t oldest = 0xFFFFFFFFu;
        for (size_t i = 0; i < dms.size(); i++) {
            if (dms[i].peer != peer && dms[i].unread == 0 && dms[i].lastActivity < oldest) {
                oldest = dms[i].lastActivity;
                victim = i;
            }
        }
        if (victim >= dms.size())
            break; // все непрочитаны - оставляем
        dms.erase(dms.begin() + victim);
    }
    for (auto &cc : dms) {
        if (!cc.isChannel && cc.peer == peer)
            return cc;
    }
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
                                       bool countUnread, uint8_t sendStatus, uint32_t reqId, bool persist)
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
                em.text == (text ? text : ""))
                return *c;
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
        // Перезапись лога - тяжёлая (весь файл до 96 КБ), не делать на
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

void GermesStore::saveMessage(const GermesMessage &m)
{
    File f = msgFs.open(kMsgPath, "a");
    if (!f)
        return;
    writeRecord(f, m);
    f.close();
}

void GermesStore::loadMessages(void)
{
    File f = msgFs.open(kMsgPath, "r");
    if (!f)
        return;
    size_t fsize = f.size();
    bool corrupt = false;
    uint32_t loaded = 0;
    while (f.available() > 0) {
        uint8_t hdr[3];
        if (f.read(hdr, 3) != 3 || hdr[0] != 'M') {
            corrupt = true;
            break;
        }
        uint16_t len = getU16(hdr + 1);
        if (len < 14 || len > kMsgRecordMax) {
            corrupt = true;
            break;
        }
        uint8_t rec[kMsgRecordMax];
        if (f.read(rec, len) != len) {
            corrupt = true;
            break;
        }
        uint8_t st = rec[13];
        if (st > kHzSendFailed || st == kHzSendPending)
            st = kHzSendOk;
        size_t tn = (size_t)len - 14;
        char txt[kMsgTextMax + 1];
        memcpy(txt, rec + 14, tn);
        txt[tn] = '\0';
        addMessage(getU32(rec), getU32(rec + 4), rec[8], getU32(rec + 9), txt, false, st, 0, false);
        loaded++;
    }
    f.close();
    ILOG_INFO("Germes: messages loaded %u%s", (unsigned)loaded, corrupt ? " (corrupt tail dropped)" : "");
    if (corrupt || fsize > kMsgCompactSize)
        rewriteMessages(); // выкинуть мусор / ужаться
}

void GermesStore::rewriteMessages(void)
{
    File f = msgFs.open(kMsgPath, "w");
    if (!f)
        return;
    for (uint8_t i = 0; i < kMaxChannels; i++) {
        for (auto &m : chanConvos[i].messages)
            writeRecord(f, m);
    }
    for (auto &c : dms) {
        for (auto &m : c.messages)
            writeRecord(f, m);
    }
    f.close();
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
    d.rank = rank;
    d.group = group;
    d.updated = now;
    // Не раздувать ОЗУ: вытеснить самую старую запись.
    while (dossierDir.size() > kMaxDossierDir) {
        auto victim = dossierDir.begin();
        for (auto it = dossierDir.begin(); it != dossierDir.end(); ++it) {
            if (it->second.updated < victim->second.updated)
                victim = it;
        }
        if (victim->first == node)
            break;
        dossierDir.erase(victim);
    }
    saveDossier(); // маяки редкие - персистим сразу, имена переживут ребут
}

void GermesStore::saveDossier(void)
{
    File f = msgFs.open(kDosPath, "w");
    if (!f)
        return;
    char line[88];
    for (auto &kv : dossierDir) {
        const GermesDossierInfo &d = kv.second;
        if (!d.callsign[0])
            continue;
        // Позывной - последний: может содержать пробелы; \r\n вычистить.
        char cs[sizeof(d.callsign)];
        strncpy(cs, d.callsign, sizeof(cs) - 1);
        cs[sizeof(cs) - 1] = '\0';
        for (char *p = cs; *p; p++) {
            if (*p == '\r' || *p == '\n')
                *p = '?';
        }
        int n = snprintf(line, sizeof(line), "%08x %u %u %u %s\n", (unsigned)kv.first, d.rank, d.group,
                         (unsigned)d.updated, cs);
        if (n > 0)
            f.write((const uint8_t *)line, (size_t)n);
    }
    f.close();
}

void GermesStore::loadDossier(void)
{
    File f = msgFs.open(kDosPath, "r");
    if (!f)
        return;
    char line[96];
    while (f.available() && dossierDir.size() < kMaxDossierDir) {
        size_t n = f.readBytesUntil('\n', line, sizeof(line) - 1);
        line[n] = '\0';
        unsigned long node = 0, rank = 0, group = 0, upd = 0;
        char cs[40] = "";
        // %39[^\n] - позывной целиком, с пробелами.
        if (sscanf(line, "%lx %lu %lu %lu %39[^\n]", &node, &rank, &group, &upd, cs) != 5 || !node || !cs[0])
            continue;
        if (rank > 3 || group > 9)
            continue;
        GermesDossierInfo &d = dossierDir[(uint32_t)node];
        GermesStrings::copyUtf8(d.callsign, sizeof(d.callsign), cs);
        d.rank = (uint8_t)rank;
        d.group = (uint8_t)group;
        d.updated = (uint32_t)upd;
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

void GermesStore::clearConvo(GermesConvo &c)
{
    c.messages.clear();
    c.unread = 0;
    c.rev++;
    if (!c.isChannel)
        dmRev++;
    rewriteMessages();
}

void GermesStore::clearAllDms(void)
{
    dms.clear();
    dmRev++;
    rewriteMessages();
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
