#pragma once
#include "germes_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Гермес» - хранилище сообщений и диалогов: оперативная память +
// append-лог /germes.msg (LittleFS). Своего отправленного в штатном
// /messages нет, поэтому без своего лога история умирала при перезагрузке.

#ifdef GERMES_UI

#include <stdint.h>
#include <map>
#include <string>
#include <vector>
#include "germes/HzDossierIdentity.h"

// Статус исходящего (GermesMessage::sendStatus).
constexpr uint8_t kHzSendOk = 0;      // отправлено / входящее
constexpr uint8_t kHzSendPending = 1; // личка ждёт ACK
constexpr uint8_t kHzSendUnknown = 3; // restart/invalid legacy status: no delivery proof
constexpr uint8_t kHzSendFailed = 2;  // не доставлено (красный пузырь)

struct GermesMessage {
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
struct GermesConvo {
    bool isChannel = false;
    uint8_t ch = 0;       // для канала
    uint32_t peer = 0;    // для лички
    std::vector<GermesMessage> messages;
    uint32_t unread = 0;
    uint32_t lastActivity = 0;
    uint32_t rev = 0; // счётчик изменений (гвард перестроений UI)
};

// Досье чужого игрока, узнанное из маяка «GM:DOSSIER:» (см. GermesView).
struct GermesDossierInfo {
    char callsign[40] = "";
    uint8_t rank = 0;
    uint8_t group = 0;
    uint32_t updated = 0; // actTime получения (0 - неизвестно)
    char rankId[HzDossierIdentity::kKeyMax + 1] = "";
    char groupId[HzDossierIdentity::kKeyMax + 1] = "";
    bool hasStableKeys = false;
};

// Информация о канале радиомодуля
struct GermesChannelInfo {
    bool known = false;
    bool disabled = true;
    bool primary = false;
    char name[16] = "";
    bool hasKey = false;  // PSK отличается от пустого
    uint8_t pskLen = 0;
};

class GermesStore
{
  public:
    static constexpr uint8_t kMaxChannels = 8;
    static constexpr size_t kMaxPerConvo = 60;
    static constexpr size_t kMaxDmConvos = 20;
    static constexpr size_t kMaxDossierDir = 64;

    GermesStore() = default;

    void setMyNode(uint32_t n); // + переразметить outgoing у загруженной истории
    uint32_t getMyNode(void) const { return myNode; }

    // Добавить сообщение (входящее/исходящее/восстановленное).
    // sendStatus/reqId - только для своих отправленных; persist=false -
    // переигрывание (загрузка файла, восстановление /messages): в лог
    // не пишет и дубли последнего сообщения пропускает.
    // Возвращает диалог, в который попало сообщение.
    GermesConvo &addMessage(uint32_t from, uint32_t to, uint8_t ch, uint32_t time, const char *text,
                             bool countUnread, uint8_t sendStatus = kHzSendOk, uint32_t reqId = 0,
                             bool persist = true, size_t archiveOffset = (size_t)-1);

    // Доставка лички: отметить pending-сообщение с reqId (false - не найдено).
    bool markTextDelivered(uint32_t reqId, bool ok);
    const GermesMessage *findTextByReq(uint32_t reqId) const;

    // Персист истории.
    void loadMessages(void);
    bool loadDmHistory(uint32_t peer); // reopen archived peer; last 60 in RAM

    // Диалог канала (создаёт при необходимости)
    GermesConvo &channelConvo(uint8_t ch);
    const GermesConvo *findChannelConvo(uint8_t ch) const;

    // Личка с узлом (создаёт при необходимости)
    GermesConvo &dmConvo(uint32_t peer);
    const GermesConvo *findDmConvo(uint32_t peer) const;

    // Список личек, отсортированный по активности (новые сверху)
    std::vector<const GermesConvo *> dmList(void) const;

    void markRead(GermesConvo &c);
    bool clearConvo(GermesConvo &c);
    bool clearAllDms(void);
    uint32_t maxDmTime(void) const; // макс. время в личках (метка для корзины)
    void clearAll(void); // лички + каналы (память;persisted чистит контроллер)
    void clearDossiers(void); // забыть чужие досье (память + файл)

    // Справочник досье (маяки): запомнить/найти по номеру узла.
    void upsertDossier(uint32_t node, const char *callsign, uint8_t rank, uint8_t group, uint32_t now);
    void upsertDossierStable(uint32_t node, const char *callsign, const char *rankId,\n                             const char *groupId, uint32_t now);
    const GermesDossierInfo *findDossier(uint32_t node) const;
    void saveDossier(void); // справочник в /germes.dos (зовётся из upsert)
    void loadDossier(void); // справочник из /germes.dos (раз при старте)

    uint32_t unreadTotal(void) const;
    uint32_t unreadChannels(void) const; // сумма по каналам
    uint32_t unreadDms(void) const;

    GermesChannelInfo channels[kMaxChannels];

    // Sticky for this boot; success later does not erase evidence of failure.
    bool dmUnreadIncomplete() const { return dmUnreadIncomplete_; }
    bool messageSaveFailed() const { return messageSaveFailure; }

    uint32_t dmRev = 0; // счётчик изменений личек (гвард экрана открытых чатов)
    void setRewritePending(void) { rewritePending = true; }
    bool takeRewritePending(void) { bool v = rewritePending; rewritePending = false; return v; }

    bool saveMessage(GermesMessage &m); // дописать одно сообщение в лог
    bool rewriteMessages(void); // preserve disk archive; update cached statuses

  private:
    enum class HistoryFilter { KeepAll, DropDm, DropChannel, DropAllDms };
    bool rewriteArchive(HistoryFilter filter, uint32_t key);
    bool loadHistory(bool onlyPeer, uint32_t peer);
    bool dmUnreadIncomplete_ = false; // sticky: unread badge covers RAM window only
    bool messageSaveFailure = false;
    bool messageWritesBlocked = false; // unreadable source or partial append
    uint32_t myNode = 0;
    bool rewritePending = false; // ACK просит перезапись лога (см. pollTools)
    GermesConvo chanConvos[kMaxChannels];
    std::vector<GermesConvo> dms;
    std::map<uint32_t, GermesDossierInfo> dossierDir;

    GermesStore(const GermesStore &) = delete;
    GermesStore &operator=(const GermesStore &) = delete;
};

#endif // GERMES_UI
