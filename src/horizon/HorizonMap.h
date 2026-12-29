#pragma once
#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)
// ПТК «Горизонт» - точки карты: данные, файлы, лимиты (см. docs/MAP.md).
#ifdef HORIZON_UI

#include "horizon/HorizonArea.h"
#include <stdint.h>
#include <string>
#include <vector>

// Тип точки (индекс едет в эфир и в CSV). Порядок = docs/MAP.md §1.3.
enum GmPoiType : uint8_t {
    HZ_POI_SIGHT = 0, // точка интереса
    HZ_POI_BASE = 1,  // база
    HZ_POI_DANGER = 2, // опасность
    HZ_POI_ANOMALY = 3, // аномалия
    HZ_POI_CACHE = 4, // схрон
    HZ_POI_COUNT = 5,
};

// Одна точка. x/y - тысячные доли (0..1000), см. docs/MAP.md §1.1.
struct GmPoi {
    char id[28] = "";
    uint32_t revision = 0, editor = 0, scope = 0; // zero for the legacy CSV format
    uint8_t type = 0;
    uint8_t tab = 0; // постоянный ID карты/этажа; 0 = прежняя одиночная карта
    std::string name;
    uint16_t x = 0;
    uint16_t y = 0;
    GmArea area;
    std::string sender;
    std::string comment;
    bool shared = true;
    bool groupOnly = false; // keep group points out of sync after reassigning a channel slot
    uint8_t ch = 0;       // канал, куда слалась точка (для удаления)
    uint32_t dmPeer = 0;  // получатель-узел (0 = всем в канал)
    // Личная копия чужой точки (пришла мне лично): здесь лежит исходный ID.
    // Копия независима - свой id, свой комментарий, своё удаление; ссылка из
    // чата находит копию по sourceId, а не по исходному id.
    char sourceId[28] = "";
    bool isGlobal(uint8_t generalCh) const;
    bool sameContent(const GmPoi &other) const;
};

// One bounded, on-demand exchange. No timers or radio traffic in idle mode.
struct GmPoiRefresh {
    // 50 x 8 fragments plus up to 128 deletions at 1.7s, with headroom for backpressure.
    // This is an upper bound, not a periodic transmission interval.
    static constexpr uint32_t kWindowMs = 20 * 60000;
    static constexpr uint32_t kCooldownMs = 60000;
    bool requested = false, responded = false;
    uint32_t requestMs = 0, responseMs = 0, nextMs = 0;
    uint8_t requestCh = 0, responseCh = 0, failures = 0, part = 0;
    // A master offers a summary. Only listeners missing data ask for it.
    struct Want { uint32_t publisher, mask, next, start; uint8_t attempts; };
    std::vector<Want> wants; // one per simultaneous publisher, capped at four
    uint32_t offerMs=0, servedMask=0;
    uint32_t answeredMask=0;
    bool offering=false, publishing=false;
    GmPoi current;
    std::vector<std::string> pending;
    void expire(uint32_t now) {
        // Retire stale flags before millis() wraps. An active batch has
        // its own deadline in mapRefreshTick, independent of the cooldown.
        if (requested && now - requestMs >= kWindowMs) requested = false;
        if (responded && now - responseMs >= kCooldownMs) responded = false;
        if (offering && now - offerMs >= kWindowMs) offering = false;
        if (!requested && !wants.empty()) wants.clear();
    }
    bool receiving(uint32_t now, uint8_t ch) const {
        return requested && ch == requestCh && now - requestMs < kWindowMs;
    }
};

struct GmPoiRemoval {
    char id[28] = {};
    uint32_t scope = 0;
    uint8_t ch = 0;
    bool own = false; // keep the deletion in the same atomic file as the point
};

struct GmMapTab {
    uint8_t id;
    std::string name;
};

// ID 0 использует исторические имена файлов; остальные — map<ID>.
void gmMapFilePath(char *out, size_t cap, uint8_t tab, bool preview);

// Три пула точек: запечённые (RO из прошивки), принятые из эфира, свои.
// Свои с shared=1 входят в общий лимит вместе с запечёнными и принятыми.
class GmMapStore
{
  public:
    static constexpr size_t kMaxShared = 50;
    static constexpr size_t kMaxPriv = 10;
    static constexpr size_t kMaxTabs = 4;
    static constexpr size_t kMaxNameChars = 20;
    static constexpr size_t kMaxCommentChars = 150;

    GmMapStore() = default;

    bool loaded = false;
    void loadAll(void); // всё из /gmmap (раз при старте)
    bool saveMy(void);
    bool saveNet(void);
    bool commitPoint(const GmPoi &value, bool own); // restore RAM if the file replacement failed
    static constexpr size_t kMaxRemovals = 128;
    const std::vector<GmPoiRemoval> &removals() const { return removed_; }
    bool retired(const char *id, uint8_t ch, uint32_t scope) const;
    bool reserved(const char *id) const;
    bool retireGlobal(const char *id, uint8_t ch, uint32_t scope, const GmPoi *replacement=nullptr);
    void saveDel(void);
    void saveDirectDismissed(void); // личные копии, удалённые локально

    const std::vector<GmMapTab> &tabs(void) const { return tabs_; }
    bool hasTab(uint8_t id) const;
    bool typeActive(uint8_t code) const {
        return code < HZ_POI_COUNT && (!customTypes_ || !typeNames_[code].empty());
    }
    const char *typeName(uint8_t code, const char *fallback) const {
        return customTypes_ && typeActive(code) ? typeNames_[code].c_str() : fallback;
    }
    const std::vector<GmPoi> &baked(void) const { return baked_; }
    const std::vector<GmPoi> &net(void) const { return net_; }
    const std::vector<GmPoi> &my(void) const { return my_; }

    size_t sharedCount(void) const; // запечённые (минус могилы) + принятые + свои общие
    size_t privCount(void) const;   // свои личные
    // Указатели живы до следующей правки пулов - использовать сразу, не хранить.
    const GmPoi *find(const char *id) const; // везде (запечённые - кроме могил)
    GmPoi *findMut(const char *id);          // только свои (правка)
    bool isMine(const char *id) const;
    bool isTombstoned(const char *id) const;
    const GmPoi *findBySource(const char *sourceId) const; // моя копия исходной точки
    bool directDismissed(const char *sourceId) const;      // копию уже удаляли
    bool upsertNet(const GmPoi &p); // принять из эфира (true = новая, false = обновили)
    bool addMy(const GmPoi &p);     // false = пул полон (не добавлено)
    bool removeEverywhere(const char *id); // стереть отовсюду (+могила для запечённой)

  private:
    bool customTypes_ = false;
    std::string typeNames_[HZ_POI_COUNT];
    std::vector<GmMapTab> tabs_;
    std::vector<GmPoi> baked_;
    std::vector<GmPoi> net_;
    std::vector<GmPoi> my_;
    std::vector<GmPoiRemoval> removed_;
    std::vector<std::string> del_;
    std::vector<std::string> directDismissed_;

    GmMapStore(const GmMapStore &) = delete;
    GmMapStore &operator=(const GmMapStore &) = delete;
};

// Order-independent summaries fit one 220-byte frame. A mismatch requests
// the bucket, never authorizes removal. Each received record is checked again.
struct GmPoiSummary {
    static constexpr unsigned count=24;
    uint32_t sums[count]={};
    static constexpr unsigned live=16; // remaining 8 groups cover only terminal deletions
    static uint32_t bucketMask(const char *id, bool deletion=false);
    GmPoiSummary(const GmMapStore &store, uint8_t ch, uint32_t scope);
    void encode(char *dst) const;
    bool difference(const char *wire, bool incomingOffer, uint32_t &mask) const;
};

// --- Протокол и формат (docs/MAP.md раздел 2) ---
size_t gmUtf8Len(const char *s); // длина в символах (не в байтах)
void gmUtf8Trunc(char *dst, size_t dstBytes, const char *src, size_t maxChars); // урезать до N символов
size_t gmChunkLen(const char *s, size_t maxBytes); // байт чанка ≤ maxBytes по границе UTF-8
void gmSanitizeField(char *s); // '|' и переводы строк -> пробел (целы CSV и эфир)
uint32_t gmPoiAuthorNode(const char *id); // число до '-', у запечённых 0
bool gmPoiIdOk(const char *id); // 1..27 символов из [0-9A-Za-z-]

// Текстовая ссылка на точку в личном чате: GM:MAPLINK:<id>|<название>.
// Живёт дольше многочастевой точки: переживает перезагрузку как обычное
// сообщение и позволяет вернуться к точке из истории диалога.
constexpr const char *kGmPoiLinkPrefix = "GM:MAPLINK:";
bool gmPoiLinkId(const char *text, char out[28]); // только корректная ссылка

#endif // HORIZON_UI
