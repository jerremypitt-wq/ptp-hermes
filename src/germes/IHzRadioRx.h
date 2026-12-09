#pragma once

#include <stddef.h>
#include <stdint.h>

// Доказательство уровня транспорта для одного живого пакета. Заполняется
// только после проверки XEdDSA и сверки ключа с авторитетным NodeDB.
// Указатель на ключ действителен только в течение синхронного callback.
struct HzRxPacketAuth {
    bool signatureVerified = false;
    uint32_t packetId = 0;
    uint8_t portnum = 0;
    const uint8_t *senderPublicKey = nullptr;
    size_t senderPublicKeySize = 0;
};

// События приложения, а не формат радиопакета. Само поле from не доказывает
// личность; для восстановленной истории transportAuth всегда пустой.
struct HzRxText {
    uint32_t from;
    uint32_t to; // 0xFFFFFFFF = всем
    uint8_t channel;
    const char *text; // NUL-строка; принадлежит вызывающему до возврата
    uint32_t timestamp; // обработчик может уточнить для журнала транспорта
    bool restored; // из истории: без звука, уведомления и ответного маяка
    HzRxPacketAuth transportAuth{};
};

struct HzRxPrivatePayload {
    uint32_t from;
    uint32_t to;
    uint32_t channel;
    const uint8_t *bytes; // принадлежит вызывающему до возврата
    size_t size;
    bool authenticated = false;
};

struct HzRxPosition {
    uint32_t node;
    int32_t latitude;
    int32_t longitude;
    int32_t altitude;
    uint32_t satellites;
    uint32_t precision;
};

// Отдельные признаки сохраняют частичные обновления и значение батареи 0%.
struct HzRxDeviceMetrics {
    uint32_t node = 0;
    bool hasBatteryLevel = false;
    uint32_t batteryLevel = 0;
    bool hasVoltage = false;
    float voltage = 0;
    bool hasChannelUtilization = false;
    float channelUtilization = 0;
    bool hasAirUtilTx = false;
    float airUtilTx = 0;
};

// Ограниченные представления: память принадлежит источнику до возврата
// callback, хранить указатели нельзя. Нулевой указатель допустим лишь при
// size=0; корректность доступного диапазона гарантирует вызывающий.
struct HzStringView {
    const char *data = nullptr;
    size_t size = 0; // байты без обязательного завершающего NUL
};
struct HzBytesView {
    const uint8_t *data = nullptr;
    size_t size = 0;
};

// Для текущего совместимого хранилища переносим ВСЕ используемые им поля,
// включая публичный ключ. Числовые коды модели и роли принадлежат источнику;
// они не являются межпротокольными идентификаторами или признаком доверия.
struct HzRxNodeUser {
    HzStringView id;
    HzStringView longName;
    HzStringView shortName;
    HzBytesView hardwareAddress;
    int32_t hardwareModel = 0;
    int32_t role = 0;
    bool licensed = false;
    HzBytesView publicKey;
    bool hasUnmessageable = false;
    bool unmessageable = false;
};

enum class HzNodeUpdateMode : uint8_t {
    UserSnapshot, // полные сведения и заданные время/признак шлюза
    NoUserSnapshot, // источник явно сообщил запись без пользователя
    UserOnly, // изменить пользователя, сохранив время и признак шлюза
};

struct HzRxNodeUpdate {
    uint32_t node = 0;
    uint32_t lastHeard = 0; // 0: использовать текущее время приложения
    uint8_t channel = 0;
    HzNodeUpdateMode mode = HzNodeUpdateMode::UserSnapshot;
    // Для синтетической заглушки: существующую запись не менять, только
    // отметить живой приём часами приложения. Не относится к NoUserSnapshot.
    bool onlyIfMissing = false;
    bool viaGateway = false;
    bool hasKey = false; // только NoUserSnapshot; для пользователя — publicKey
    HzRxNodeUser user;
};

enum class HzNodeWriteResult : uint8_t { Inserted, Updated, Unchanged, Full, Invalid, Unavailable };

class IHzRadioRx
{
  public:
    virtual ~IHzRadioRx() = default;
    virtual void onRadioText(HzRxText &message) = 0;
    // true = приложение распознало данные, НЕ ACK и не подтверждение доставки.
    virtual bool onRadioPrivatePayload(const HzRxPrivatePayload &payload) = 0;
    virtual HzNodeWriteResult onRadioNode(const HzRxNodeUpdate &update) = 0;
    virtual void onRadioNodeRemoved(uint32_t node) = 0;
    virtual void onRadioPosition(const HzRxPosition &position) = 0;
    virtual void onRadioMetrics(const HzRxDeviceMetrics &metrics) = 0;
    virtual void onRadioSignal(uint32_t node, int32_t rssi, float snr) = 0;
    virtual void onRadioHops(uint32_t node, uint8_t hops) = 0;
    // Живой приём: отметка берётся из часов приложения, не из чужого узла.
    virtual void onRadioHeard(uint32_t node) = 0;
};
