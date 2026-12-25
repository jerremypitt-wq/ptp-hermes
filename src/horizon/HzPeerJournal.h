#pragma once

#include "horizon/IHzRadioRx.h" // только нейтральные HzStringView / HzBytesView
#include <array>
#include <stddef.h>
#include <stdint.h>

// Два независимых слота будущего постоянного хранилища. Реальной реализации
// для LittleFS/ESP пока нет: интерфейс нельзя считать гарантией сохранности.
//
// Обязательный контракт реализации:
// - read() возвращает Missing ТОЛЬКО при достоверном отсутствии файла в
//   смонтированной и исправной ФС; ошибки, включая неизвестное состояние
//   монтирования/чтения/закрытия, возвращаются как Error. Found означает, что
//   прочитан весь слот: used <= capacity, без невидимого суффикса. TooLarge
//   означает, что слот не поместился в буфер; он не должен обрезаться до Found.
// - replace() затрагивает только указанный слот, а не другой. Durable означает
//   полную атомарную замену и её сохранение после потери питания; иначе
//   возвращается Indeterminate: старое или новое содержимое может остаться.
//   Caller НЕ может считать Indeterminate ни успехом, ни отсутствием записи.
// - Один владелец, согласованное последовательное чтение и никаких параллельных
//   изменений, включая вторые экземпляры и операции вне этого интерфейса.
//   Размер и доступность переданного диапазона обеспечивает вызывающий.
// Переименование/flush в конкретной ФС ещё нужно доказать; обычное false из
// Arduino FS::open/exists недостаточно для реализации этого контракта.
class IHzPeerSlots
{
  public:
    enum class Read : uint8_t { Found, Missing, TooLarge, Error };
    enum class Write : uint8_t { Durable, Indeterminate };
    virtual ~IHzPeerSlots() = default;
    virtual Read read(uint8_t slot, uint8_t *buffer, size_t capacity, size_t &used) = 0;
    virtual Write replace(uint8_t slot, const uint8_t *bytes, size_t size) = 0;
};

// Только сохраняемые сведения о записи узла, НЕ полный NodeInfo/история чата.
// Объявленный открытый ключ и ID не удостоверены; здесь нет секретных ключей,
// проверки личности, шифрования или права отправлять личку.
struct HzSavedPeer {
    static constexpr size_t kLongNameBytes = 39;
    static constexpr size_t kShortNameBytes = 4;
    static constexpr size_t kPublicKeyBytes = 32;

    uint32_t id = 0;
    char longName[kLongNameBytes + 1]{};
    char shortName[kShortNameBytes + 1]{};
    uint8_t advertisedKey[kPublicKeyBytes]{};
    uint8_t advertisedKeySize = 0; // 0 или 32; не признак доверия
};

struct HzPeerUpdate {
    uint32_t id = 0;
    HzStringView longName; // пустая строка не стирает ранее известное имя
    HzStringView shortName;
    HzBytesView advertisedKey; // пустой ключ не стирает известный; 32 байта либо 0
};

// Независимое экспериментальное хранилище: в прошивку/радио не подключено.
// Нет автоматического вытеснения НИКАКИХ записей, в том числе всех личек.
// При Full или KeyConflict изменение не происходит; явное eraseExplicit —
// отдельное действие вызывающего, не механизм автоматического вытеснения.
//
// Формат локальных снимков версионирован, но не является сетевым протоколом.
// CRC обнаруживает лишь часть случайных повреждений: это НЕ аутентификация,
// защита от подмены или отката двух слотов. Бэкенд и вызывающий обязаны
// обеспечить эксклюзивный доступ. Методы синхронны и не потокобезопасны.
class HzPeerJournalCore
{
  public:
    static constexpr size_t kMaximumCapacity = 250; // предел эксперимента, не сети
    static constexpr size_t kHeaderBytes = 16;
    static constexpr size_t kRecordBytes = 83;
    static constexpr size_t kTrailerBytes = 4;

    enum class State : uint8_t {
        NotOpened, Ready, Uninitialized, IoError, TooLarge, Corrupt, Unsupported, Inconsistent, Uncertain,
        InvalidConfiguration
    };
    enum class Result : uint8_t {
        Saved, Unchanged, Full, Invalid, KeyConflict, NotReady, Indeterminate, GenerationExhausted
    };

    HzPeerJournalCore(const HzPeerJournalCore &) = delete;
    HzPeerJournalCore &operator=(const HzPeerJournalCore &) = delete;
    HzPeerJournalCore(HzPeerJournalCore &&) = delete;
    HzPeerJournalCore &operator=(HzPeerJournalCore &&) = delete;

    // Открытие не создаёт, не восстанавливает и не перезаписывает файлы.
    // ВАЖНО: слот 0 поколения 1 без слота 1 принимается как Ready: новая
    // установка неотличима от внешней потери ранее записанного поколения 2.
    // Отсутствие обоих слотов даёт Uninitialized, но не доказывает их новизну.
    // CRC/поколения не обнаруживают все удаления и откаты. После любой
    // неопределённой записи повторное open() обязательно.
    State open();
    // Повторно проверить оба слота и их соответствие RAM без записи. Ошибка
    // блокирует дальнейшие изменения до open(); фонового мониторинга здесь нет.
    // check() также не устраняет неоднозначность поколения 1 после перезапуска.
    State check();
    State state() const { return state_; }
    size_t capacity() const { return capacity_; }
    // Не готовое хранилище не раскрывает старый RAM-снимок как актуальный.
    size_t count() const { return state_ == State::Ready ? count_ : 0; }
    uint64_t generation() const { return state_ == State::Ready ? generation_ : 0; }
    bool copyPeer(uint32_t id, HzSavedPeer &out) const;
    // Снимок по индексу для обхода; порядок не фиксирован после явного удаления.
    // Не сохраняет указатели в хранилище; при ошибке обнуляет out.
    bool copyPeerAt(size_t index, HzSavedPeer &out) const;

    // Только явная первичная инициализация после подтверждённого отсутствия
    // ОБОИХ слотов. Missing не отличает новую ФС от их внешнего удаления:
    // вызывающий обязан отдельно проверить происхождение и предупредить человека.
    Result initializeNew();

    // Пустые поля обновления не стирают известные. Другой непустой ключ уже
    // известного узла возвращает KeyConflict без замены и без записи. Первый
    // ключ всё равно НЕ считается проверенным. Вводные диапазоны принадлежат
    // вызывающему до возврата; embedded NUL и некорректные размеры отклоняются.
    Result remember(const HzPeerUpdate &update);
    // Исключительно явное удаление по действию владельца. Проверки авторизации
    // и связанные история/избранное/UI — обязанности будущего вызывающего.
    Result eraseExplicit(uint32_t id);

  protected:
    HzPeerJournalCore(IHzPeerSlots &slots, HzSavedPeer *peers, size_t capacity, uint8_t *scratch, size_t scratchSize);

  private:
    struct Meta { uint64_t generation = 0; uint16_t count = 0; };
    enum class Probe : uint8_t { Found, Missing, IoError, TooLarge, Corrupt, Unsupported };
    enum class Change : uint8_t { None, Append, Update, Erase };

    Probe readSlot(uint8_t slot, Meta &meta);
    void decodePeers(const Meta &meta);
    bool currentMatches(const Meta &meta) const;
    bool proposedMatches(const Meta &meta, Change change, size_t index, const HzSavedPeer *replacement) const;
    bool verifyBeforeWrite();
    size_t encode(uint64_t generation, Change change, size_t index, const HzSavedPeer *replacement);
    Result commit(Change change, size_t index, const HzSavedPeer *replacement);
    State fail(State state);

    IHzPeerSlots &slots_;
    HzSavedPeer *peers_;
    const size_t capacity_;
    uint8_t *scratch_;
    const size_t scratchSize_;
    const bool configured_;
    State state_ = State::NotOpened;
    size_t count_ = 0;
    uint64_t generation_ = 0;
    uint8_t active_ = 0;
};

namespace HzPeerJournalDetail {
template <size_t Capacity> struct Storage {
    std::array<HzSavedPeer, Capacity> peers{};
    std::array<uint8_t, HzPeerJournalCore::kHeaderBytes + Capacity * HzPeerJournalCore::kRecordBytes +
                            HzPeerJournalCore::kTrailerBytes> scratch{};
};
} // namespace HzPeerJournalDetail

// Никакого heap: память принадлежит объекту. Большие экземпляры нельзя класть
// на стек ESP-задачи; бюджет RAM и износ флеша (полный снимок на изменение)
// ещё нужно измерить до подключения. Capacity задаётся в диапазоне 0..250.
template <size_t Capacity>
class HzPeerJournal final : private HzPeerJournalDetail::Storage<Capacity>, public HzPeerJournalCore
{
    static_assert(Capacity <= kMaximumCapacity, "peer journal capacity exceeds its experimental limit");
    using Storage = HzPeerJournalDetail::Storage<Capacity>;

  public:
    explicit HzPeerJournal(IHzPeerSlots &slots)
        : Storage(), HzPeerJournalCore(slots, this->peers.data(), Capacity, this->scratch.data(), this->scratch.size()) {}
};
