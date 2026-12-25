#pragma once

#include <stddef.h>
#include <stdint.h>

// Только поля, нужные экранам и выбору параметров отправки. Это не база
// ключей и не удостоверение личности. Строки всегда указывают на NUL-строку,
// принадлежат источнику и действительны до изменения/удаления записи или
// уничтожения источника. Как и прежний NodeStore, контракт не потокобезопасен.
struct HzNodeInfo {
    uint32_t id = 0;
    uint32_t lastHeard = 0;
    int32_t rssi = 0;
    float snr = 0;
    uint8_t channel = 0;
    int8_t hopsAway = -1;
    bool hasUser = false;
    // Есть непустое имя для списка контактов, не синтетическая заглушка.
    // Это критерий отображения, а не проверка подлинности или допуск в сеть.
    bool hasContactName = false;
    bool hasSignal = false; // прежний критерий отображения SNR
    const char *longName = "";
    const char *shortName = "";
};

class IHzNodeSource
{
  public:
    using Visitor = void (*)(const void *context, const HzNodeInfo &node);
    virtual ~IHzNodeSource() = default;
    // При отсутствии записи возвращает false и сбрасывает out.
    virtual bool findNode(uint32_t id, HzNodeInfo &out) const = 0;
    virtual size_t nodeCount() const = 0;
    // Синхронный обход; context и сам снимок живут только до возврата.
    // При неизменной базе ID уникальны, а число записей равно nodeCount().
    // Изменять/удалять записи источника во время обхода нельзя.
    virtual void visitNodes(const void *context, Visitor visitor) const = 0;
};
