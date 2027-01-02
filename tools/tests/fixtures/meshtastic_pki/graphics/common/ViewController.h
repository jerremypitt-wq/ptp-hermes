#pragma once

// Test-only transport and log doubles for the two actual pinned
// ViewController::send methods inserted into pki_path_harness.cpp.
#include <cstddef>
#include <cstdint>
#include "meshtastic/mesh.pb.h"

struct FakeClient {
    meshtastic_ToRadio last = meshtastic_ToRadio_init_zero;
    unsigned calls = 0;
    bool accept = true;
    bool send(meshtastic_ToRadio &&packet) { ++calls; last = packet; return accept; }
};

struct LogMessage { enum Kind { eDefault }; };
struct LogMessageEnv {
    LogMessageEnv(uint32_t, uint32_t, uint8_t, uint32_t, LogMessage::Kind, bool, size_t, const uint8_t *) {}
};
struct FakeLog {
    bool clear() { return false; }
    unsigned writes = 0;
    void write(const LogMessageEnv &) { ++writes; }
};

class ViewController
{
  public:
    virtual ~ViewController() = default;
    virtual void sendTextMessage(uint32_t, uint8_t, uint8_t, uint32_t, uint32_t, bool, const char *);
    virtual void removeTextMessages(uint32_t, uint32_t, uint8_t) {}
    virtual bool sendConfig(const meshtastic_User &, uint32_t) { return false; }
    virtual bool requestReset(bool, uint32_t) { return false; }

  protected:
    virtual bool send(uint32_t, uint8_t, uint8_t, uint32_t, meshtastic_PortNum, bool, bool,
                      const unsigned char *, size_t);
    FakeClient *client = nullptr;
    FakeLog log;
    uint32_t myNodeNum = 7;
};
