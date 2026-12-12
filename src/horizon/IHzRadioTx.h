#pragma once

#include <stdint.h>
#include <stddef.h>

// Исходящая часть шва между приложением и радиостеком. Здесь нет protobuf,
// драйверов или типов Meshtastic. Для входящих событий и чтения/записи узлов
// есть отдельные контракты; остальные настройки, ACK и само хранение ещё
// завязаны на стек.
struct HzTextOptions {
    uint8_t channel;
    uint8_t hopLimit;
    uint32_t timestamp;
    uint32_t requestId;
};

// Ни одно из этих значений не означает доставку: для неё нужен отдельный ACK.
// Старый контроллер не возвращает результат текста, поэтому отвечает Unknown.
// Новый стек сможет явно отклонить отправку, например при отсутствии ключа.
enum class HzTxResult : uint8_t { Rejected, Unknown, Queued };

// Только состояние прежней автоматической настройки имени, не проверка
// личности/права доступа и не результат доставки или применения настройки.
enum class HzAutoOwnerState : uint8_t { NotReady, AlreadyNamed, FactoryDefault };

class IHzRadioTx
{
  public:
    virtual ~IHzRadioTx() = default;

    // Строка принадлежит вызывающему и действительна только до возврата.
    // Queued = принята в очередь, Unknown = результат неизвестен. Даже Queued
    // не является подтверждением доставки. Rejected = точно не отправлена.
    virtual HzTxResult sendChannelText(const HzTextOptions &options, const char *text) = 0;
    // Direct означает адресацию одному узлу, а НЕ гарантию конфиденциальности.
    // Текущий Meshtastic-адаптер отклоняет неизвестный, неполный или отмеченный
    // плохим ключ в своём экранном кэше и иначе запрашивает PKI; фактическое
    // шифрование и личность через этот интерфейс не подтверждаются. Бэкенд
    // закрытой сети обязан отдельно проверять доверие и не допускать downgrade.
    virtual HzTxResult sendDirectText(uint32_t peer, const HzTextOptions &options, const char *text) = 0;
    virtual HzTxResult sendPrivatePayload(uint32_t peer, uint8_t channel, uint8_t hopLimit,
                                          const uint8_t *payload, size_t size)
    {
        (void)peer; (void)channel; (void)hopLimit; (void)payload; (void)size;
        return HzTxResult::Rejected;
    }

    virtual bool broadcastPrivatePayload(uint8_t, uint8_t, const uint8_t *, size_t) { return false; }
    // true означает только принятие нижним уровнем, не доставку получателям.
    virtual bool broadcastTime(uint8_t channel, uint8_t hopLimit, uint32_t epoch) = 0;
    // Удалить вторую, принадлежащую радиостеку копию журнала сообщений.
    virtual void clearMessageHistory() = 0;
    // Отправить настройку отображаемых имён владельца по явному действию;
    // НЕ изменять локальный кэш до получения nodeinfo. true — только результат
    // нижнего API, не подтверждение применения. Строки действуют до возврата.
    virtual bool configureOwnerNames(uint32_t node, const char *longName, const char *shortName) = 0;

    // Автоматическое изменение отделено от имени в UI. Бэкенд использует
    // запись своей базы для переданного node; корректный ID собственного узла
    // предоставляет вызывающий. Неизвестное состояние по умолчанию запрещает
    // действие. В tryAutoOwnerNames условия повторно проверяются перед запросом;
    // пустые или нулевые имена отклоняются. FactoryDefault в
    // ответе try означает лишь вызов нижнего API, не постановку в очередь или
    // применение; AlreadyNamed не отправляет. Строки действуют до возврата.
    // Это не аутентификация и не гарантия безопасной перезагрузки. Вызывающий
    // отвечает за состояние соединения и синхронизацию; контракт без блокировок.
    virtual HzAutoOwnerState autoOwnerState(uint32_t) const { return HzAutoOwnerState::NotReady; }
    virtual HzAutoOwnerState tryAutoOwnerNames(uint32_t, const char *, const char *)
    {
        return HzAutoOwnerState::NotReady;
    }
};
