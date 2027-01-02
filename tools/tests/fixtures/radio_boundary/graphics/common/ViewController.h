#pragma once
#include <cstddef>
#include <cstdint>
#include "meshtastic/mesh.pb.h"

// Сигнатуры соответствуют устройству f77bb70 и форку 9ec70c8.
class ViewController
{
  public:
    virtual ~ViewController() = default;
    virtual void sendTextMessage(uint32_t, uint8_t, uint8_t, uint32_t, uint32_t, bool, const char *) {}
    struct TestLog {
        unsigned clears = 0;
        bool failure = false;
        bool clear() { ++clears; return failure; }
    } log;
    virtual void removeTextMessages(uint32_t, uint32_t, uint8_t) {}
    virtual bool sendConfig(const meshtastic_User &, uint32_t) { return false; }
    virtual bool requestReset(bool, uint32_t) { return false; }

  protected:
    virtual bool send(uint32_t, uint8_t, uint8_t, uint32_t, meshtastic_PortNum, bool, bool,
                      const unsigned char *, size_t)
    {
        return false;
    }
};
