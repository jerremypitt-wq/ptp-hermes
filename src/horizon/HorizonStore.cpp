#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Горизонт» - хранилище сообщений.
#ifdef HORIZON_UI

#include "horizon/HorizonStore.h"
#include "horizon/HorizonActivity.h"
#include "horizon/HorizonStrings.h"
#include "horizon/HzDossierProfileMap.h"
#include "util/ILog.h" // счётчик загрузки сообщений в лог
#include <algorithm>
#include <memory>
#include <new>
#include <string.h>

#if defined(ARCH_PORTDUINO)
#include "PortduinoFS.h"
static fs::FS &msgFs = PortduinoFS;
#else
#include "LittleFS.h"
static fs::FS &msgFs = LittleFS;
#endif

namespace {
constexpr const char *kMsgPath = "/horizon.msg";
constexpr const char *kDosTemp = "/horizon.dos.tmp";
constexpr const char *kDosPath = "/horizon.dos"; // справочник досье (текст)
constexpr size_t kMsgTextMax = 233; // полный предел входной Meshtastic payload
constexpr size_t kMsgRecordMax = 14 + kMsgTextMax;
constexpr const char *kMsgTempPath = "/horizon.msg.tmp";

bool stableDossierKey(const char *key)
{
    return key && HzDossierIdentity::validKey(key, strlen(key));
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
size_t encodeRecord(uint8_t *hdr, const HorizonMessage &m)
{
    size_t tn = m.text.size();
    if (tn > kMsgTextMax) {
        ILOG_ERROR("Horizon: message record rejected (text too long: %u)", (unsigned)tn);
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
// Cold replay is sequential. Avoid two FS/VFS calls per record without
// moving a full page onto the UI stack. Low heap uses the original reader.
class HistoryReader {
    static constexpr size_t capacity = 1024;
    File &file;
    std::unique_ptr<uint8_t[]> buffer;
    size_t remaining, pos = 0, end = 0;
  public:
    HistoryReader(File &f, size_t total) : file(f),
        buffer(total >= capacity ? new (std::nothrow) uint8_t[capacity] : nullptr), remaining(total) {}
    size_t read(uint8_t *out, size_t count)
    {
        if (!buffer) return file.read(out, count);
        size_t copied = 0;
        while (copied < count) {
            if (pos == end) {
                if (!remaining) break;
                const size_t request = remaining < capacity ? remaining : capacity;
                end = file.read(buffer.get(), request);
                pos = 0;
                if (end > request) return copied;
                // Keep the readable prefix but never retry past a short read.
                remaining = end == request ? remaining - end : 0;
                if (!end) break;
            }
            const size_t n = count - copied < end - pos ? count - copied : end - pos;
            memcpy(out + copied, buffer.get() + pos, n);
            copied += n;
            pos += n;
        }
        return copied;
    }
};

void orderRestored(HorizonConvo &c)
{
    if (!c.restoreHead) return;
    auto &v = c.messages;
    std::rotate(v.begin(), v.begin() + c.restoreHead, v.end());
    c.restoreHead = 0;
}

// Bounded raw iterator: distinguish EOF (by size) from a failed read.
// Preserve original bytes rather than re-encoding uncached archive records.
template <class Reader>
bool readRecord(Reader &f, size_t total, size_t &offset, uint8_t *record, size_t &size)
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

void HorizonStore::setMyNode(uint32_t n)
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
    HorizonConvo self = dms[selfIdx];
    dms.erase(dms.begin() + selfIdx);
    for (auto &m : self.messages) {
        uint32_t peer = (m.from == n) ? m.to : m.from;
        if (peer == n || peer == 0 || peer == 0xFFFFFFFFu)
            continue; // настоящий self→self: показывать негде и некому
        HorizonConvo &c = dmConvo(peer);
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

HorizonConvo &HorizonStore::channelConvo(uint8_t ch)
{
    if (ch >= kMaxChannels)
        ch = 0;
    HorizonConvo &c = chanConvos[ch];
    c.isChannel = true;
    c.ch = ch;
    return c;
}

const HorizonConvo *HorizonStore::findChannelConvo(uint8_t ch) const
{
    if (ch >= kMaxChannels)
        return nullptr;
    return &chanConvos[ch];
}

HorizonConvo &HorizonStore::dmConvo(uint32_t peer)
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
        outsideUnread += dms[victim].unread;
        dms.erase(dms.begin() + victim); // disk archive is independent of this cache
    }
    HorizonConvo c;
    c.peer = peer;
    c.partialUnread = outsideUnread != 0;
    dms.push_back(c);
    return dms.back();
}

const HorizonConvo *HorizonStore::findDmConvo(uint32_t peer) const
{
    for (auto &c : dms) {
        if (!c.isChannel && c.peer == peer)
            return &c;
    }
    return nullptr;
}

HorizonConvo &HorizonStore::addMessage(uint32_t from, uint32_t to, uint8_t ch, uint32_t time, const char *text,
                                       bool countUnread, uint8_t sendStatus, uint32_t reqId, bool persist, size_t archiveOffset)
{
    bool isBroadcast = (to == 0xFFFFFFFFu);
    HorizonConvo *c = nullptr;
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
    HorizonMessage m;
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
    const bool unread = countUnread && !m.outgoing;
    if (persist) {
        if (!saveMessage(c->messages.back(), unread) && unread) dmUnreadIncomplete_ = true;
    } else if (unread && archiveOffset == (size_t)-1) {
        dmUnreadIncomplete_ = true;
    }
    return *c;
}

bool HorizonStore::markTextDelivered(uint32_t reqId, bool ok)
{
    return resolveText(reqId, ok ? kHzSendOk : kHzSendFailed);
}

bool HorizonStore::expireText(uint32_t reqId)
{
    return resolveText(reqId, kHzSendUnknown);
}

bool HorizonStore::resolveText(uint32_t reqId, uint8_t status)
{
    const bool ok = status == kHzSendOk;
    if (reqId == 0)
        return false;
    size_t position = (size_t)-1;
    for (auto &t : tracking) {
        if (t.request != reqId || t.result) continue;
        position = t.position;
        if (status == kHzSendUnknown) {
            // encodeRecord already stored this pending record as unknown.
            t = {};
        } else if (cursorCount < kCursorLimit) {
            cursors[cursorCount++] = {t.crc, t.position + 1, uint8_t(ok ? 2 : 3)};
            t = {};
            indexDirty = true;
        } else {
            // Keep the result until the next checked fold, even if evicted.
            t.result = ok ? 2 : 3;
            compactPending = true;
        }
        break;
    }
    auto sweep = [reqId, status, position](HorizonConvo &c) {
        for (auto &m : c.messages) {
            if (m.outgoing && ((m.reqId == reqId && m.sendStatus == kHzSendPending) ||
                               (position != (size_t)-1 && position == m.archiveOffset))) {
                m.sendStatus = status;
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
    if (hit && position == (size_t)-1 && status != kHzSendUnknown) compactPending = true;
    hit = hit || position != (size_t)-1;
    if (hit) {
        if (hitDm)
            dmRev++;
        // Keep flash I/O off the packet callback.
        if (status != kHzSendUnknown) setRewritePending();
    }
    return hit;
}

namespace {
constexpr char kReadFile[] = "/horizon.idx";
constexpr char kReadTmp[] = "/horizon.idx.tmp";
// V1 extends only the status of newly received messages. Old records have
// no unread evidence. A legacy reader treats this status as unknown.
constexpr uint8_t kIncomingUnread = 0x80;

uint32_t readCrc(const uint8_t *p, size_t n)
{
    uint32_t v = UINT32_MAX;
    while (n--) {
        v ^= *p++;
        for (int i = 0; i < 8; ++i)
            v = (v >> 1) ^ ((v & 1u) ? 0xedb88320u : 0u);
    }
    return ~v;
}

bool replaceReadFile(const uint8_t *bytes, size_t size)
{
    File f = msgFs.open(kReadTmp, "w");
    if (!f) return false;
    bool ok = f.write(bytes, size) == size;
    f.close();
    if (!ok) return false;
    File verify = msgFs.open(kReadTmp, "r");
    if (!verify) return false;
    ok = verify.size() == size;
    uint8_t chunk[64];
    for (size_t pos = 0; ok && pos < size; pos += sizeof(chunk)) {
        const size_t n = (std::min)(sizeof(chunk), size - pos);
        ok = verify.read(chunk, n) == n && !memcmp(chunk, bytes + pos, n);
    }
    verify.close();
    return ok && msgFs.rename(kReadTmp, kReadFile);
}
} // namespace

bool HorizonStore::loadCursors(size_t bytes)
{
    if (cursorsLoaded) return true;
    File file = msgFs.open(kReadFile, "r");
    if (!file) {
        cursorsLoaded = !msgFs.exists(kReadFile);
        return cursorsLoaded;
    }
    uint8_t data[8 + 9 * kCursorLimit];
    const size_t n = file.size();
    const bool valid = n >= 8 && n <= sizeof(data) && (n - 8) % 9 == 0 &&
                       file.read(data, n) == n && !memcmp(data, "HZI1", 4) &&
                       getU32(data + n - 4) == readCrc(data, n - 4);
    file.close();
    if (!valid) return false;
    const size_t count = (n - 8) / 9;
    for (size_t i = 0; i < count; ++i) {
        const auto *p = data + 4 + 9 * i;
        const uint32_t key = getU32(p + 1), end = getU32(p + 5);
        if (p[0] > 3 || (p[0] == 1 && key >= kMaxChannels) || !end || end > bytes) return false;
        for (size_t j = 0; j < i; ++j)
            if ((p[0] < 2 && cursors[j].kind == p[0] && cursors[j].key == key) ||
                (p[0] >= 2 && cursors[j].kind >= 2 && cursors[j].end == end)) return false;
        cursors[i] = {key, end, p[0]};
    }
    cursorCount = count;
    indexOnDisk = cursorsLoaded = true;
    return true;
}

bool HorizonStore::isRead(uint32_t from, uint32_t to, uint8_t ch, size_t pos) const
{
    const bool channel = to == UINT32_MAX;
    const uint32_t key = channel ? ch : from;
    for (size_t i = 0; i < cursorCount; ++i) {
        const auto &c = cursors[i];
        if (channel == c.kind && key == c.key) return pos < c.end;
    }
    return false;
}

bool HorizonStore::advanceCursor(const HorizonConvo &c)
{
    if (messageWritesBlocked || !archiveBytes || archiveBytes == (size_t)-1 ||
        !loadCursors(archiveBytes)) return false;
    const uint32_t key = c.isChannel ? c.ch : c.peer;
    size_t index = 0;
    while (index < cursorCount &&
           (cursors[index].kind != c.isChannel || cursors[index].key != key)) ++index;
    if (index == kCursorLimit) {
        // Fold a full table into the existing checked archive replacement.
        if (!rewriteMessages()) return false;
        index = 0;
    }
    const Cursor old = cursors[index];
    const size_t count = cursorCount;
    cursors[index] = {key, (uint32_t)archiveBytes, uint8_t(c.isChannel)};
    if (index == count) ++cursorCount;
    if (saveIndex()) return true;
    cursorCount = count;
    cursors[index] = old;
    return false;
}

bool HorizonStore::saveIndex()
{
    const size_t count = cursorCount;
    uint8_t data[8 + 9 * kCursorLimit];
    memcpy(data, "HZI1", 4);
    for (size_t i = 0; i < count; ++i) {
        const auto &item = cursors[i];
        auto *p = data + 4 + 9 * i;
        p[0] = item.kind;
        putU32(p + 1, item.key);
        putU32(p + 5, item.end);
    }
    const size_t n = 4 + 9 * count;
    putU32(data + n, readCrc(data, n));
    if (!replaceReadFile(data, n + 4)) return false;
    indexOnDisk = true;
    indexDirty = false;
    return true;
}

namespace {
uint32_t identityCrc(uint8_t *record, size_t size)
{
    const uint8_t status = record[16];
    record[16] = 0;
    const auto crc = readCrc(record, size);
    record[16] = status;
    return crc;
}
} // namespace

bool HorizonStore::applyDelivery(uint8_t *record, size_t size, size_t pos, uint32_t &seen) const
{
    for (size_t i = 0; i < cursorCount; ++i) {
        const auto &entry = cursors[i];
        if (entry.kind < 2 || entry.end != pos + 1) continue;
        if (record[16] == kIncomingUnread || identityCrc(record, size) != entry.key)
            return false;
        record[16] = entry.kind == 2 ? kHzSendOk : kHzSendFailed;
        seen |= uint32_t(1) << i;
        break;
    }
    return true;
}

bool HorizonStore::allDeliveriesSeen(uint32_t seen) const
{
    for (size_t i = 0; i < cursorCount; ++i)
        if (cursors[i].kind >= 2 && !(seen & (uint32_t(1) << i))) return false;
    return true;
}

bool HorizonStore::flushDeliveryUpdates()
{
    if (messageWritesBlocked) return false;
    if (compactPending || cursorCount == kCursorLimit) {
        if (rewriteMessages()) return true;
    } else if (!indexDirty || saveIndex()) {
        return true;
    }
    messageSaveFailure = true;
    setRewritePending();
    return false;
}

bool HorizonStore::checkArchiveSize(size_t bytes)
{
    if (archiveBytes != (size_t)-1 && bytes != archiveBytes) {
        messageSaveFailure = messageWritesBlocked = true;
        ILOG_ERROR("Horizon: unexpected archive size; writes blocked");
        return false;
    }
    archiveBytes = bytes;
    return true;
}

bool HorizonStore::saveMessage(HorizonMessage &m, bool unread)
{
    if (messageWritesBlocked)
        return false;
    uint8_t record[3 + kMsgRecordMax];
    const size_t size = encodeRecord(record, m);
    if (!size) {
        messageSaveFailure = true;
        return false;
    }
    if (unread) record[16] = kIncomingUnread;
    // Append mode would silently recreate a missing archive.
    if (archiveBytes != (size_t)-1 && archiveBytes && !msgFs.exists(kMsgPath))
        return checkArchiveSize(0);
    File f = msgFs.open(kMsgPath, "a");
    const size_t offset = f ? f.size() : 0;
    bool ok = f && checkArchiveSize(offset) && loadCursors(offset) && f.write(record, size) == size;
    if (f) f.close();
    if (ok) {
        // File::close has no result. Verify just the new record, in bounded
        // chunks, before publishing a position for subsequent delivery ACKs.
        File verify = msgFs.open(kMsgPath, "r");
        ok = verify && verify.size() == offset + size && (!offset || verify.seek(offset));
        uint8_t bytes[64];
        for (size_t i = 0; ok && i < size; i += sizeof(bytes)) {
            const size_t n = size - i < sizeof(bytes) ? size - i : sizeof(bytes);
            ok = verify.read(bytes, n) == n && !memcmp(record + i, bytes, n);
        }
        if (verify) verify.close();
        if (ok) {
            archiveBytes = offset + size;
            m.archiveOffset = offset;
            if (m.reqId && m.outgoing && m.sendStatus == kHzSendPending) {
                for (auto &t : tracking) {
                    if (t.request) continue;
                    t = {m.reqId, identityCrc(record, size), (uint32_t)offset, 0};
                    break;
                }
            }
        }
    }
    if (!ok) {
        // A partial append may have left an invalid tail. Never append behind
        // it or compact it away from the limited RAM cache.
        messageSaveFailure = messageWritesBlocked = true;
        ILOG_ERROR("Horizon: message append failed; history writes blocked");
    }
    return ok;
}

void HorizonStore::loadMessages(void)
{
    loadHistory(false, 0);
}

void HorizonStore::scanArchive(HzArchivePage &page, size_t budget) const
{
    using State = HzArchivePage::State;
    if (page.state != State::Start && page.state != State::Scanning)
        return;
    if (!myNode || page.peer == myNode || page.peer == UINT32_MAX ||
        (page.state == State::Scanning && (page.owner != myNode || page.revision != archiveRevision))) {
        page.fail();
        return;
    }
    File file = msgFs.open(kMsgPath, "r");
    if (!file) {
        if (page.state == State::Start && !msgFs.exists(kMsgPath))
            page.state = State::Ready;
        else
            page.fail();
        return;
    }
    if (page.state == State::Start) {
        page.owner = myNode;
        page.revision = archiveRevision;
        page.total = file.size();
        page.rows.reserve(HzArchivePage::Limit);
        page.state = State::Scanning;
    }
    if (file.size() < page.total || (page.offset && !file.seek(page.offset))) {
        file.close();
        page.fail();
        return;
    }
    const bool ascending = (page.peer == 0) != page.reverse;
    auto before = [ascending](uint32_t a, uint32_t b) { return ascending ? a < b : a > b; };
    uint8_t record[3 + kMsgRecordMax];
    while (budget && page.offset < page.total) {
        --budget;
        const uint32_t position = (uint32_t)page.offset + 1;
        size_t size = 0;
        if (!readRecord(file, page.total, page.offset, record, size)) {
            file.close();
            page.fail();
            return;
        }
        const uint32_t from = getU32(record + 3), to = getU32(record + 7);
        if (to == UINT32_MAX || (from != myNode && to != myNode))
            continue;
        const uint32_t peer = from == myNode ? to : from;
        if (!peer || peer == UINT32_MAX || peer == myNode || (page.peer && page.peer != peer))
            continue;
        const uint32_t key = page.peer ? position : peer;
        if (page.cursor && !before(page.cursor, key)) {
            (page.reverse ? page.next : page.previous) = true;
            continue;
        }
        auto &rows = page.rows;
        size_t at = 0;
        while (at < rows.size() && before(rows[at].key, key))
            ++at;
        if (at == rows.size() || rows[at].key != key) {
            if (rows.size() == HzArchivePage::Limit) {
                (page.reverse ? page.previous : page.next) = true;
                if (at == rows.size())
                    continue;
                rows.pop_back();
            }
            rows.insert(rows.begin() + at, HzArchivePage::Row{key, 0, false, {}});
        }
        auto &row = rows[at];
        row.time = getU32(record + 12);
        row.outgoing = from == myNode;
        if (!row.outgoing && record[16] == kIncomingUnread &&
            !isRead(from, to, record[11], position - 1))
            ++row.unread;
        if (page.peer)
            row.text.assign(reinterpret_cast<const char *>(record + 17), size - 17);
    }
    file.close();
    if (page.offset == page.total) {
        if (page.reverse)
            std::reverse(page.rows.begin(), page.rows.end());
        page.state = State::Ready;
    }
}

bool HorizonStore::loadDmHistory(uint32_t peer)
{
    // Existing cache may contain unsaved/pending messages: do not replace it.
    const auto *existing = findDmConvo(peer);
    if (existing && !existing->partialUnread)
        return true;
    if (!myNode || !peer || peer == myNode)
        return false;
    return loadHistory(true, peer);
}

bool HorizonStore::loadHistory(bool onlyPeer, uint32_t peer)
{
    File f = msgFs.open(kMsgPath, "r");
    if (!f) {
        if (msgFs.exists(kMsgPath)) {
            messageSaveFailure = messageWritesBlocked = true;
            return false;
        }
        if (checkArchiveSize(0) && loadCursors(0)) return true;
        messageSaveFailure = messageWritesBlocked = dmUnreadIncomplete_ = true;
        return false;
    }
    const size_t total = f.size();
    if (!checkArchiveSize(total)) {
        f.close();
        return false;
    }
    if (!loadCursors(total)) {
        messageSaveFailure = messageWritesBlocked = dmUnreadIncomplete_ = true;
        // A broken cursor must never hide messages. Replay conservatively.
    }
    uint32_t peerUnread = 0, seen = 0;
    HistoryReader reader(f, total);
    // A cold pass visits each archive position exactly once. Replays into
    // an existing cache must keep the original deduplication semantics.
    bool cold = !onlyPeer && dms.empty();
    for (const auto &c : chanConvos) cold = cold && c.messages.empty();
    size_t offset = 0;
    uint8_t record[3 + kMsgRecordMax];
    bool ok = true;
    while (offset < total) {
        const size_t position = offset;
        size_t size = 0;
        if (!readRecord(reader, total, offset, record, size)) {
            ok = false;
            break;
        }
        const uint32_t from = getU32(record + 3), to = getU32(record + 7);
        if (onlyPeer && (to == 0xffffffffu || (from == myNode ? to : from) != peer))
            continue;
        if (!applyDelivery(record, size, position, seen)) {
            messageSaveFailure = messageWritesBlocked = true;
            record[16] = kHzSendUnknown;
        }
        const bool unread = record[16] == kIncomingUnread && from != myNode &&
                            !isRead(from, to, record[11], position);
        if (onlyPeer && unread) ++peerUnread;
        uint8_t status = record[16] == kIncomingUnread ? kHzSendOk : record[16];
        if (status > kHzSendUnknown || status == kHzSendPending)
            status = kHzSendUnknown;
        char text[kMsgTextMax + 1];
        const size_t length = size - 17;
        memcpy(text, record + 17, length);
        text[length] = '\0';
        const uint32_t time = getU32(record + 12);
        if (cold) {
            const bool broadcast = to == UINT32_MAX;
            auto &c = broadcast ? channelConvo(record[11]) : dmConvo(from == myNode ? to : from);
            if (unread) ++c.unread;
            auto &v = c.messages;
            // Keep a rolling window while timestamps are ordered. Reuse
            // the evicted string allocation and avoid shifting 60 objects.
            if (v.empty() || time >= c.lastActivity) {
                static_assert(kMaxPerConvo <= UINT8_MAX, "restore head overflow");
                const bool full = v.size() == kMaxPerConvo;
                if (!full) v.emplace_back();
                auto &m = full ? v[c.restoreHead] : v.back();
                if (full) c.restoreHead = (c.restoreHead + 1) % kMaxPerConvo;
                m.from = from;
                m.to = to;
                m.ch = record[11];
                m.time = time;
                m.text = text;
                m.outgoing = from == myNode;
                m.sendStatus = status;
                m.archiveOffset = position;
                m.reqId = 0;
                c.lastActivity = time;
                ++c.rev;
                if (!broadcast) ++dmRev;
                continue;
            }
            // Clock correction: switch back to stable sorted insertion.
            orderRestored(c);
        }
        addMessage(from, to, record[11], time, text, false, status, 0, false, position);
    }
    f.close();
    if (!onlyPeer && !allDeliveriesSeen(seen)) ok = false;
    if (ok && onlyPeer && findDmConvo(peer)) {
        auto &c = dmConvo(peer);
        if (peerUnread < c.unread || peerUnread - c.unread > outsideUnread) {
            dmUnreadIncomplete_ = true;
            return false;
        }
        outsideUnread -= peerUnread - c.unread;
        c.unread = peerUnread;
        c.partialUnread = false;
    }
    if (cold) {
        for (auto &c : chanConvos) orderRestored(c);
        for (auto &c : dms) orderRestored(c);
    }
    if (!ok) {
        messageSaveFailure = messageWritesBlocked = true;
        dmUnreadIncomplete_ = true;
        ILOG_ERROR("Horizon: history read failed; original retained, writes blocked");
    }
    return ok;
}

bool HorizonStore::rewriteMessages(void)
{
    return rewriteArchive(HistoryFilter::KeepAll, 0);
}

bool HorizonStore::rewriteArchive(HistoryFilter filter, uint32_t key)
{
    if (messageWritesBlocked)
        return false;
    auto fail = [this]() {
        messageSaveFailure = true;
        ILOG_ERROR("Horizon: archive rewrite failed; original retained");
        return false;
    };
    if (!cursorsLoaded) {
        File original = msgFs.open(kMsgPath, "r");
        const size_t total = original ? original.size() : 0;
        if (original) original.close();
        if (!loadCursors(total)) {
            messageWritesBlocked = true;
            return fail();
        }
    }
    // Deleting records moves offsets. Commit read flags first, then retire
    // old cursors before any positions can be reused after a power cut.
    if (filter != HistoryFilter::KeepAll && cursorCount && !rewriteMessages()) return fail();
    // The archive, NOT the bounded UI cache, is the source of truth.
    // Keep only a mapping for cached records; disk records stream
    // through a 250-byte buffer. No whole-archive allocation.
    struct Cached { HorizonMessage *message; size_t newOffset; };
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
    uint32_t nextPositions[16]{};
    auto visit = [&](auto emit) {
        uint32_t seen = 0;
        uint32_t tracked = 0;
        File source = msgFs.open(kMsgPath, "r");
        if (!source && msgFs.exists(kMsgPath)) {
            messageWritesBlocked = true;
            return false;
        }
        size_t offset = 0, outputOffset = 0;
        const size_t total = source ? source.size() : 0;
        if (!checkArchiveSize(total)) {
            if (source) source.close();
            return false;
        }
        // The disk positions and cache are both sorted. A single forward
        // pass must account for every cached offset, even when filtering.
        auto current = cached.begin();
        uint8_t record[3 + kMsgRecordMax];
        while (offset < total) {
            const size_t position = offset;
            size_t size = 0;
            if (!readRecord(source, total, offset, record, size)) {
                messageWritesBlocked = true;
                source.close();
                return false;
            }
            const bool tagged = record[16] == kIncomingUnread;
            if (tagged && isRead(getU32(record + 3), getU32(record + 7), record[11], position))
                record[16] = kHzSendOk;
            const bool retain = keep(getU32(record + 3), getU32(record + 7), record[11]);
            if (current != cached.end() && current->message->archiveOffset == position) {
                auto entry = current++;
                // Offset distinguishes identical messages sent in one second.
                const auto &m = *entry->message;
                // A stale position alone must never redirect an ACK.
                if (getU32(record + 3) != m.from || getU32(record + 7) != m.to ||
                    record[11] != m.ch || getU32(record + 12) != m.time ||
                    size != 17 + m.text.size() || memcmp(record + 17, m.text.data(), size - 17)) {
                    messageWritesBlocked = true;
                    source.close();
                    return false;
                }
                const auto status = m.sendStatus;
                if (!tagged) record[16] = status == kHzSendPending ? kHzSendUnknown : status;
                if (retain) entry->newOffset = outputOffset;
            }
            if (!applyDelivery(record, size, position, seen)) {
                messageWritesBlocked = true;
                source.close();
                return false;
            }
            for (size_t i = 0; i < 16; ++i) {
                const auto &t = tracking[i];
                if (!t.request || t.position != position) continue;
                if (identityCrc(record, size) != t.crc) {
                    messageWritesBlocked = true;
                    source.close();
                    return false;
                }
                tracked |= uint32_t(1) << i;
                if (t.result) record[16] = t.result == 2 ? kHzSendOk : kHzSendFailed;
                nextPositions[i] = retain ? (uint32_t)outputOffset : UINT32_MAX;
            }
            if (!retain) continue;
            if (!emit(record, size)) { source.close(); return false; }
            outputOffset += size;
        }
        if (source) source.close();
        for (size_t i = 0; i < 16; ++i) {
            if (tracking[i].request && !(tracked & (uint32_t(1) << i))) {
                messageWritesBlocked = true;
                return false;
            }
        }
        if (!allDeliveriesSeen(seen) || (current != cached.end() && current->message->archiveOffset != (size_t)-1)) {
            messageWritesBlocked = true;
            return false;
        }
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
    ++archiveRevision;
    archiveBytes = expectedSize;
    // Publish new positions only AFTER commit; failed replacement must not
    // attach later ACKs to positions in an uncommitted temporary file.
    for (auto &entry : cached) entry.message->archiveOffset = entry.newOffset;
    for (size_t i = 0; i < 16; ++i) {
        auto &t = tracking[i];
        if (t.result || nextPositions[i] == UINT32_MAX) t = {};
        else if (t.request) t.position = nextPositions[i];
    }
    compactPending = indexDirty = false;
    if (cursorCount) {
        if (indexOnDisk && !msgFs.remove(kReadFile)) return fail();
        indexOnDisk = false;
        cursorCount = 0;
    }
    return true;
}

std::vector<const HorizonConvo *> HorizonStore::dmList(void) const
{
    std::vector<const HorizonConvo *> out;
    for (auto &c : dms) {
        // Чат с самим собой не показываем никогда (остаток восстановления
        // истории до setMyNode; содержимое разбирает сам setMyNode).
        if (!c.messages.empty() && c.peer != myNode)
            out.push_back(&c);
    }
    std::sort(out.begin(), out.end(),
              [](const HorizonConvo *a, const HorizonConvo *b) { return a->lastActivity > b->lastActivity; });
    return out;
}

void HorizonStore::upsertDossierStable(uint32_t node, const char *callsign, const char *rankId,
                                      const char *groupId, uint32_t now, bool restored)
{
    if (!node || !callsign || !*callsign || !stableDossierKey(rankId) || !stableDossierKey(groupId))
        return;
    HorizonDossierInfo &d = dossierDir[node];
    // updated is an eviction hint. Keep live recency in RAM and include
    // it in the next real directory change. Retry any failed save.
    if (d.hasStableKeys && !strcmp(d.callsign, callsign) &&
        !strcmp(d.rankId, rankId) && !strcmp(d.groupId, groupId)) {
        if (restored) return;
        d.updated = now;
        if (!dossierDirty) ++horizonActivity().unchanged;
        if (dossierDirty && !saveDossier())
            ILOG_ERROR("Horizon: dossier save failed");
        return;
    }
    HorizonStrings::copyUtf8(d.callsign, sizeof(d.callsign), callsign);
    strncpy(d.rankId, rankId, sizeof(d.rankId) - 1);
    d.rankId[sizeof(d.rankId) - 1] = '\0';
    strncpy(d.groupId, groupId, sizeof(d.groupId) - 1);
    d.groupId[sizeof(d.groupId) - 1] = '\0';
    d.hasStableKeys = true;
    d.rank = HzDossierProfileMap::rankIndex(d.rankId);
    uint8_t localGroup = 0;
    d.group = HzDossierProfileMap::groupIndex(d.groupId, localGroup) ? localGroup : 0; // unknown profile group is neutral
    d.updated = now;
    if (dossierDir.size() > kMaxDossierDir) {
        // Equal or unknown timestamps are common before clock synchronization.
        auto victim = dossierDir.end();
        for (auto it = dossierDir.begin(); it != dossierDir.end(); ++it) {
            if (it->first != node && (victim == dossierDir.end() || it->second.updated < victim->second.updated))
                victim = it;
        }
        if (victim != dossierDir.end())
            dossierDir.erase(victim);
    }
    // Controller log remains the recovery source until the end of replay.
    // Live updates still commit immediately, including any pending changes.
    dossierDirty = true;
    if (!restored && !saveDossier())
        ILOG_ERROR("Horizon: dossier save failed");
}

bool HorizonStore::saveDossier(void)
{
    if (dossierReadFailed)
        return false; // never replace an unreadable directory with a partial cache
    // Serialize twice to verify the closed file without holding another directory in RAM.
    size_t written = 0;
    for (int pass = 0; pass < 2; ++pass) {
        File f = msgFs.open(kDosTemp, pass ? "r" : "w");
        if (!f) {
            if (pass) msgFs.remove(kDosTemp);
            return false;
        }
        bool ok = !pass || f.size() == written;
        for (const auto &kv : dossierDir) {
            const HorizonDossierInfo &d = kv.second;
            if (!ok || !d.callsign[0] || !stableDossierKey(d.rankId) || !stableDossierKey(d.groupId)) {
                ok = false;
                break;
            }
            char line[256];
            const int n = snprintf(line, sizeof(line), "v3 %08x %u %s %s %s\n",
                                   (unsigned)kv.first, (unsigned)d.updated, d.rankId, d.groupId, d.callsign);
            if (n <= 0 || (size_t)n >= sizeof(line)) {
                ok = false;
                break;
            }
            for (int i = 0; i < n - 1; ++i)
                if (line[i] == '\r' || line[i] == '\n') line[i] = '?';
            const size_t count = (size_t)n;
            if (pass) {
                uint8_t actual[sizeof(line)];
                ok = f.read(actual, count) == count && memcmp(actual, line, count) == 0;
            } else {
                ok = f.write(reinterpret_cast<const uint8_t *>(line), count) == count;
                written += count;
            }
            if (!ok)
                break;
        }
        f.close();
        if (!ok) {
            msgFs.remove(kDosTemp);
            return false;
        }
    }
    if (msgFs.rename(kDosTemp, kDosPath)) {
        ++horizonActivity().directoryWrites;
        dossierDirty = false;
        return true;
    }
    msgFs.remove(kDosTemp);
    return false;
}

void HorizonStore::loadDossier(void)
{
    File f = msgFs.open(kDosPath, "r");
    if (!f) {
        dossierReadFailed = msgFs.exists(kDosPath);
        return;
    }
    char line[256];
    auto accept = [&]() {
        if (dossierDir.size() >= kMaxDossierDir)
            return;
        unsigned long node = 0, updated = 0;
        char rankKey[64] = "", groupKey[64] = "", callsign[40] = "";
        if (sscanf(line, "v3 %lx %lu %63s %63s %39[^\n]",
                   &node, &updated, rankKey, groupKey, callsign) != 5 ||
            !node || !callsign[0] || !stableDossierKey(rankKey) || !stableDossierKey(groupKey))
            return;
        HorizonDossierInfo &d = dossierDir[(uint32_t)node];
        HorizonStrings::copyUtf8(d.callsign, sizeof(d.callsign), callsign);
        strncpy(d.rankId, rankKey, sizeof(d.rankId) - 1);
        d.rankId[sizeof(d.rankId) - 1] = '\0';
        strncpy(d.groupId, groupKey, sizeof(d.groupId) - 1);
        d.groupId[sizeof(d.groupId) - 1] = '\0';
        d.hasStableKeys = true;
        d.rank = HzDossierProfileMap::rankIndex(d.rankId);
        uint8_t localGroup = 0;
        d.group = HzDossierProfileMap::groupIndex(d.groupId, localGroup) ? localGroup : 0;
        d.updated = (uint32_t)updated;
    };
    size_t remaining = f.size();
    size_t length = 0;
    bool skip = false;
    uint8_t bytes[128];
    while (remaining) {
        const size_t count = (std::min)(remaining, sizeof(bytes));
        if (f.read(bytes, count) != count)
            break;
        remaining -= count;
        for (size_t i = 0; i < count; ++i) {
            if (bytes[i] == '\n') {
                if (!skip && length) {
                    line[length] = 0;
                    accept();
                }
                length = 0;
                skip = false;
            } else if (!bytes[i] || length == sizeof(line) - 1) {
                skip = true;
            } else if (!skip) {
                line[length++] = (char)bytes[i];
            }
        }
    }
    f.close();
    dossierReadFailed = remaining != 0 || length != 0 || skip;
    if (dossierReadFailed)
        ILOG_ERROR("Horizon: incomplete dossier file, writes suspended");
}

const HorizonDossierInfo *HorizonStore::findDossier(uint32_t node) const
{
    auto it = dossierDir.find(node);
    return it != dossierDir.end() ? &it->second : nullptr;
}

void HorizonStore::markRead(HorizonConvo &c)
{
    if (!c.isChannel && c.partialUnread && !loadDmHistory(c.peer)) return;
    if (!c.unread) return;
    if (!advanceCursor(c)) {
        messageSaveFailure = true;
        return;
    }
    c.unread = 0;
}

bool HorizonStore::clearConvo(HorizonConvo &c)
{
    if (!c.isChannel && c.partialUnread && !loadDmHistory(c.peer)) return false;
    if (!rewriteArchive(c.isChannel ? HistoryFilter::DropChannel : HistoryFilter::DropDm,
                        c.isChannel ? c.ch : c.peer))
        return false;
    c.messages.clear();
    c.unread = 0;
    c.rev++;
    if (!c.isChannel) dmRev++;
    return true;
}

bool HorizonStore::clearAllDms(void)
{
    if (!rewriteArchive(HistoryFilter::DropAllDms, 0)) return false;
    dms.clear();
    outsideUnread = 0;
    dmUnreadIncomplete_ = false;
    dmRev++;
    return true;
}

uint32_t HorizonStore::maxDmTime(void) const
{
    uint32_t m = 0;
    for (auto &c : dms) {
        if (c.lastActivity > m)
            m = c.lastActivity;
    }
    return m;
}

bool HorizonStore::clearAll(void)
{
    if ((msgFs.exists(kReadTmp) && !msgFs.remove(kReadTmp)) ||
        (msgFs.exists(kMsgTempPath) && !msgFs.remove(kMsgTempPath)) ||
        (msgFs.exists(kMsgPath) && !msgFs.remove(kMsgPath))) {
        messageSaveFailure = true;
        return false;
    }
    // A failed archive removal must leave its index intact. If index
    // removal fails after clearing, never reuse those byte positions.
    const bool indexLeft = (indexOnDisk || msgFs.exists(kReadFile)) && !msgFs.remove(kReadFile);
    // The archive is gone even if deleting its index failed. Drop its RAM
    // copy and invalidate page scans. Never write using stale offsets.
    if (indexLeft) messageSaveFailure = true;
    indexOnDisk = indexLeft;
    for (auto &t : tracking) t = {};
    compactPending = indexDirty = false;
    cursorCount = 0;
    cursorsLoaded = true;
    archiveBytes = 0;
    messageWritesBlocked = indexLeft;
    rewritePending = false;
    dms.clear();
    outsideUnread = 0;
    dmUnreadIncomplete_ = false;
    dmRev++;
    for (uint8_t i = 0; i < kMaxChannels; i++) {
        chanConvos[i].messages.clear();
        chanConvos[i].unread = 0;
        chanConvos[i].lastActivity = 0;
        chanConvos[i].partialUnread = false;
        chanConvos[i].rev++;
    }
    ++archiveRevision;
    return !indexLeft;
}

bool HorizonStore::clearDossiers(void)
{
    if ((msgFs.exists(kDosTemp) && !msgFs.remove(kDosTemp)) ||
        (msgFs.exists(kDosPath) && !msgFs.remove(kDosPath))) {
        ILOG_ERROR("Horizon: dossier clear failed");
        return false;
    }
    dossierDir.clear();
    dossierDirty = false;
    dossierReadFailed = false;
    return true;
}

uint32_t HorizonStore::unreadTotal(void) const
{
    return unreadChannels() + unreadDms();
}

uint32_t HorizonStore::unreadChannels(void) const
{
    uint32_t n = 0;
    for (uint8_t i = 0; i < kMaxChannels; i++)
        n += chanConvos[i].unread;
    return n;
}

uint32_t HorizonStore::unreadDms(void) const
{
    uint32_t n = outsideUnread;
    for (auto &c : dms) {
        if (c.peer == myNode)
            continue; // чат с собой не считаем (см. dmList)
        n += c.unread;
    }
    return n;
}

#endif // HORIZON_UI
