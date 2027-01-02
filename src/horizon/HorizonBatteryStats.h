#pragma once
#include "horizon_target.h"
#ifdef HORIZON_UI
#include <stdint.h>

// Use the device tick only. RTC, USB, display state and fuel gauge are unrelated.
class GmDeviceRuntime {
  public:
    void load();
    uint32_t seconds(uint32_t nowMs) const;
    void checkpoint(uint32_t nowMs);
    bool save(uint32_t nowMs);
    bool resetRuntime(uint32_t nowMs);
    bool persistenceBlocked = false;
    bool saveFailed = false;

  private:
    uint64_t totalMs = 0;
    uint32_t lastMs = 0, savedAt = 0;
    uint64_t elapsed(uint32_t nowMs) const;
    bool commit(uint64_t value, uint32_t nowMs);
};
#endif
