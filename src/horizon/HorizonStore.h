#pragma once
#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Горизонт» - хранилище сообщений и диалогов: оперативная память +
// append-лог /horizon.msg (LittleFS). Своего отправленного в штатном
// /messages нет, поэтому без своего лога история умирала при перезагрузке.

#ifdef HORIZON_UI

#include <stdint.h>
#include <map>
#include <string>
#include <vector>
#include "horizon/HzDossierIdentity.h"
#include "horizon/HzArchivePage.h"

// Статус исходящего (HorizonMessage::sendStatus).
constexpr uint8_t kHzSendOk = 0;      // отправлено / входящее
constexpr uint8_t kHzSendPending = 1; // личка ждёт ACK
constexpr uint8_t kHzSendUnknown = 3; // restart/invalid legacy status: no delivery proof
constexpr uint8_t kHzSendFailed = 2;  // не доставлено (красный пузырь)

// Local-only metadata. Radio text always enters the archive as kHzSendOk.
constexpr uint8_t kHzWalletNotice = 0x40;

struct HorizonMessage {
    uint32_t from = 0;
    uint32_t to = 0;
    uint8_t ch = 0;
    uint32_t time = 0;
    std::string text;
    bool outgoing = false; // отправлено с этого прибора
    uint8_t sendStatus = kHzSendOk;
    size_t archiveOffset = (size_t)-1; // RAM-only identity in the append log
    uint32_t reqId = 0; // id запроса для сопоставления ACK (только pending)
};

// Диалог: либо канал (isChannel), либо личка с узлом peer.
struct HorizonConvo {
    bool isChannel = false;
    uint8_t ch = 0;       // для канала
    uint32_t peer = 0;    // для лички
    std::vector<HorizonMessage> messages;
    bool partialUnread = false; // older records may lie outside this cache
    uint8_t restoreHead = 0; // nonzero only during a synchronous cold replay
    uint32_t unread = 0;
    uint32_t lastActivity = 0;
    uint32_t rev = 0; // счётчик изменений (гвард перестроений UI)
};

// Досье чужого игрока, полученное в стабильном профильном формате.
struct HorizonDossierInfo {
    char callsign[40] = "";
    uint8_t rank = 0;
    uint8_t group = 0;
    uint32_t updated = 0; // actTime получения (0 - неизвестно)
    char rankId[HzDossierIdentity::kKeyMax + 1] = "";
    char groupId[HzDossierIdentity::kKeyMax + 1] = "";
    bool hasStableKeys = false;
};

// Информация о канале радиомодуля
struct HorizonChannelInfo {
    bool known = false;
    bool disabled = true;
    bool primary = false;
    char name[16] = "";
    bool hasKey = false;  // PSK отличается от пустого
    uint8_t pskLen = 0;
};

class HorizonStore
{
  public:
    static constexpr uint8_t kMaxChannels = 8;
    static constexpr size_t kMaxPerConvo = 60;
    static constexpr size_t kMaxDmConvos = 20;
    static constexpr size_t kMaxDossierDir = 64;

    HorizonStore() = default;

    void setMyNode(uint32_t n); // + переразметить outgoing у загруженной истории
    uint32_t getMyNode(void) const { return myNode; }

    // Добавить сообщение (входящее/исходящее/восстановленное).
    // sendStatus/reqId - только для своих отправленных; persist=false -
    // переигрывание (загрузка файла, восстановление /messages): в лог
    // не пишет и дубли последнего сообщения пропускает.
    // Возвращает диалог, в который попало сообщение.
    HorizonConvo &addMessage(uint32_t from, uint32_t to, uint8_t ch, uint32_t time, const char *text,
                             bool countUnread, uint8_t sendStatus = kHzSendOk, uint32_t reqId = 0,
                             bool persist = true, size_t archiveOffset = (size_t)-1);

    // Доставка лички: отметить pending-сообщение с reqId (false - не найдено).
    bool markTextDelivered(uint32_t reqId, bool ok);
    bool expireText(uint32_t reqId); // нет подтверждения, исход неизвестен

    // Персист истории.
    void loadMessages(void);
    void scanArchive(HzArchivePage &page, size_t budget = 32) const;
    bool loadDmHistory(uint32_t peer); // reopen archived peer; last 60 in RAM

    // Диалог канала (создаёт при необходимости)
    HorizonConvo &channelConvo(uint8_t ch);
    const HorizonConvo *findChannelConvo(uint8_t ch) const;

    // Личка с узлом (создаёт при необходимости)
    HorizonConvo &dmConvo(uint32_t peer);
    const HorizonConvo *findDmConvo(uint32_t peer) const;

    // Список личек, отсортированный по активности (новые сверху)
    std::vector<const HorizonConvo *> dmList(void) const;

    void markRead(HorizonConvo &c);
    bool clearConvo(HorizonConvo &c);
    bool clearAllDms(void);
    uint32_t maxDmTime(void) const; // макс. время в личках (метка для корзины)
    bool clearAll(void); // файл истории, затем кэш
    bool clearDossiers(void); // забыть чужие досье (память + файл)

    // Справочник досье (стабильные профильные ID): запомнить/найти по номеру узла.
    void upsertDossierStable(uint32_t node, const char *callsign, const char *rankId,
                             const char *groupId, uint32_t now, bool restored = false);
    const HorizonDossierInfo *findDossier(uint32_t node) const;
    bool flushRestoredDossiers() { return !dossierDirty || saveDossier(); }
    bool saveDossier(void); // справочник в /horizon.dos (зовётся из upsert)
    void loadDossier(void); // справочник из /horizon.dos (раз при старте)

    uint32_t unreadTotal(void) const;
    uint32_t unreadChannels(void) const; // сумма по каналам
    uint32_t unreadDms(void) const;

    HorizonChannelInfo channels[kMaxChannels];

    // Sticky for this boot; success later does not erase evidence of failure.
    bool dmUnreadIncomplete() const { return dmUnreadIncomplete_; }
    bool messageSaveFailed() const { return messageSaveFailure; }

    uint32_t dmRev = 0; // счётчик изменений личек (гвард экрана открытых чатов)
    void setRewritePending(void) { rewritePending = true; }
    bool takeRewritePending(void) { bool v = rewritePending; rewritePending = false; return v; }

    bool saveMessage(HorizonMessage &m, bool unread = false); // дописать одно сообщение в лог
    bool flushDeliveryUpdates();
    bool rewriteMessages(void); // preserve disk archive; update cached statuses

  private:
    enum class HistoryFilter { KeepAll, DropDm, DropChannel, DropAllDms };
    bool rewriteArchive(HistoryFilter filter, uint32_t key);
    bool loadHistory(bool onlyPeer, uint32_t peer);
    // HZI1. 0/1 = DM/channel read boundary. 2/3 = delivered/failed,
    // keyed by the record CRC and one-based byte position.
    struct Cursor { uint32_t key, end; uint8_t kind; };
    struct Tracking { uint32_t request, crc, position; uint8_t result; };
    bool resolveText(uint32_t reqId, uint8_t status);
    Tracking tracking[16]{}; // same bound as HorizonView::pendingTexts
    bool indexDirty = false, compactPending = false;
    bool saveIndex();
    bool applyDelivery(uint8_t *record, size_t size, size_t pos, uint32_t &seen) const;
    bool allDeliveriesSeen(uint32_t seen) const;
    static constexpr size_t kCursorLimit = 32;
    Cursor cursors[kCursorLimit]{};
    size_t cursorCount = 0;
    bool cursorsLoaded = false, indexOnDisk = false;
    bool loadCursors(size_t bytes);
    bool advanceCursor(const HorizonConvo &c);
    bool isRead(uint32_t from, uint32_t to, uint8_t ch, size_t pos) const;
    uint32_t outsideUnread = 0;
    bool dmUnreadIncomplete_ = false;
    bool messageSaveFailure = false;
    bool messageWritesBlocked = false; // unreadable source or partial append
    size_t archiveBytes = (size_t)-1; // previously observed size, unknown before first access
    bool checkArchiveSize(size_t bytes);
    uint32_t archiveRevision = 0;
    uint32_t myNode = 0;
    bool rewritePending = false; // ACK просит перезапись лога (см. pollTools)
    HorizonConvo chanConvos[kMaxChannels];
    std::vector<HorizonConvo> dms;
    std::map<uint32_t, HorizonDossierInfo> dossierDir;
    bool dossierReadFailed = false;
    bool dossierDirty = false;

    HorizonStore(const HorizonStore &) = delete;
    HorizonStore &operator=(const HorizonStore &) = delete;
};

#endif // HORIZON_UI
