#pragma once
#include "horizon_target.h"

#ifdef HORIZON_UI
#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
#include <Arduino.h> // до NodeStore/LVGL: IRAM_ATTR для LV_ATTRIBUTE_FAST_MEM
#endif
#include "horizon/IHzRadioTx.h"
#include "horizon/IHzNodeSource.h"
#include "horizon/IHzNodeWriter.h"
#include "graphics/common/NodeStore.h"
#include "graphics/common/ViewController.h"

// Адаптер текущего стека. Владеет кэшем Meshtastic NodeStore;
// чтение, запись и выбор режима лички используют одну и ту же базу. Базовый
// MeshtasticView хранит сырой указатель, текущий singleton живёт до перезагрузки.
// Это НЕ самостоятельная база, радио или переключатель на будущий HzMesh.
class GmMeshtasticController : public ViewController, public IHzRadioTx, public IHzNodeSource, public IHzNodeWriter
{
  public:
    GmMeshtasticController() = default;
    // Интерфейсы и callbacks заимствуют адрес контроллера; копирование и
    // перемещение разрушили бы привязку к его единственной базе/клиенту.
    GmMeshtasticController(const GmMeshtasticController &) = delete;
    GmMeshtasticController &operator=(const GmMeshtasticController &) = delete;
    GmMeshtasticController(GmMeshtasticController &&) = delete;
    GmMeshtasticController &operator=(GmMeshtasticController &&) = delete;

    HzTxResult sendChannelText(const HzTextOptions &options, const char *text) override;
    HzTxResult sendDirectText(uint32_t peer, const HzTextOptions &options, const char *text) override;
    HzTxResult sendPrivatePayload(uint32_t peer, uint8_t channel, uint8_t hopLimit,
                                  const uint8_t *payload, size_t size) override;
    bool broadcastPrivatePayload(uint8_t channel, uint8_t hopLimit, const uint8_t *payload, size_t size) override;
    bool broadcastTime(uint8_t channel, uint8_t hopLimit, uint32_t epoch) override;
    void clearMessageHistory() override;
    bool configureOwnerNames(uint32_t node, const char *longName, const char *shortName) override;
    HzAutoOwnerState autoOwnerState(uint32_t node) const override;
    HzAutoOwnerState tryAutoOwnerNames(uint32_t node, const char *longName, const char *shortName) override;

    bool findNode(uint32_t id, HzNodeInfo &out) const override;
    size_t nodeCount() const override;
    void visitNodes(const void *context, Visitor visitor) const override;

    HzNodeWriteResult upsertNode(const HzRxNodeUpdate &update, uint32_t localNode, uint32_t now,
                                void *context, BeforeEvict beforeEvict) override;
    void updatePosition(const HzRxPosition &position) override;
    void updateMetrics(const HzRxDeviceMetrics &metrics) override;
    void updateSignal(uint32_t node, int32_t rssi, float snr) override;
    void updateHops(uint32_t node, uint8_t hops) override;
    void updateLastHeard(uint32_t node, uint32_t timestamp) override;
    bool removeNode(uint32_t node) override;

  protected:
    // Только для расширений конкретного Meshtastic-транспорта и его тестов;
    // UI и HorizonView не получают прямой доступ к реализации хранилища.
    NodeStore &meshtasticNodes() { return nodes_; }

  private:
    NodeStore nodes_;
    HzTxResult sendTextTo(uint32_t destination, const HzTextOptions &options, bool usePkc, const char *text);
};
#endif // HORIZON_UI
