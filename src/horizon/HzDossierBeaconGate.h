#pragma once

#include <stdint.h>

// Coalesces dossier announcements and applies a minimum interval between
// attempts. A rejected request remains pending; acceptance only means that
// the lower transport API did not explicitly reject it, not radio delivery.
class HzDossierBeaconGate
{
  public:
    void request(void) { pending_ = true; }

    bool pending(void) const { return pending_; }

    bool due(uint32_t nowMs, uint32_t minIntervalMs) const
    {
        return pending_ && (!attempted_ || (uint32_t)(nowMs - lastAttemptMs_) >= minIntervalMs);
    }

    void noteAttempt(uint32_t nowMs, bool accepted)
    {
        attempted_ = true;
        lastAttemptMs_ = nowMs;
        if (accepted)
            pending_ = false;
    }

  private:
    bool pending_ = false;
    bool attempted_ = false;
    uint32_t lastAttemptMs_ = 0;
};
