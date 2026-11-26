#pragma once

#include "IHzRadioRx.h"

// Синхронное изменение той же базы, что видна через IHzNodeSource. Строки и
// байты события заимствованы только до возврата. Контракт не потокобезопасен.
class IHzNodeWriter
{
  public:
    // Вызывается ДО вытеснения записи, чтобы приложение очистило связанные
    // сведения (например, контакты группы). Callback не должен изменять базу
    // узлов или повторно входить в writer.
    using BeforeEvict = void (*)(void *context, uint32_t node);
    virtual ~IHzNodeWriter() = default;

    // localNode должен быть защищён от автоматического вытеснения; now —
    // fallback для нулевой метки и, у некоторых реализаций, вход для выбора.
    // onlyIfMissing не перезаписывает запись; отметку живого приёма в этом
    // случае отдельно выставляет IHzRadioRx. Обнаруженные несоответствия
    // формата отклоняются ДО любых удалений; память указателей проверяет
    // вызывающий. Full означает, что новую запись не удалось добавить, и не
    // должен сопровождаться удалением или вызовом BeforeEvict. Текущий
    // Meshtastic-адаптер консервативно не вытесняет АВТОМАТИЧЕСКИ вообще:
    // полнота истории личек пока не подтверждена. Другой writer, допускающий
    // вытеснение, обязан отдельно обеспечить выбранную защиту всех личек;
    // этот интерфейс не проверяет полноту истории за реализацию. removeNode —
    // отдельная операция; интерфейс сам не делает несколько вызовов атомарными.
    virtual HzNodeWriteResult upsertNode(const HzRxNodeUpdate &update, uint32_t localNode, uint32_t now,
                                        void *context, BeforeEvict beforeEvict) = 0;
    // Обновления ниже не создают отсутствующую запись. Метрики частичные:
    // отсутствующее поле оставляет прежнее значение.
    virtual void updatePosition(const HzRxPosition &position) = 0;
    virtual void updateMetrics(const HzRxDeviceMetrics &metrics) = 0;
    virtual void updateSignal(uint32_t node, int32_t rssi, float snr) = 0;
    virtual void updateHops(uint32_t node, uint8_t hops) = 0;
    virtual void updateLastHeard(uint32_t node, uint32_t timestamp) = 0;
    virtual bool removeNode(uint32_t node) = 0;
};
