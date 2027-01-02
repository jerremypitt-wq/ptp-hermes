#pragma once

#include <stdint.h>

// Coalesces dossier announcements and applies a minimum interval between
// attempts. A rejected request remains pending; acceptance only means that
// the lower transport API did not explicitly reject it, not radio delivery.
class HzDossierBeaconGate
{
  public:
    void request(void) { pending_ = true; }

    // Discovery replies and queries expire with the network. A coalesced
    // local edit or periodic announcement must survive that cancellation.
    void requestForNetwork() { networkPending_ = true; }
    void forgetNetwork() { networkPending_ = false; }

    // A recent accepted attempt can cover the automatic refresh. Rebase on
    // that attempt so the next refresh still stays inside the normal period.
    // Never cancel a pending edit, discovery request or rejected attempt.
    uint32_t requestPeriodic(uint32_t nowMs, uint32_t minIntervalMs)
    {
        if (!pending() && attempted_ && nowMs - lastAttemptMs_ < minIntervalMs)
            return lastAttemptMs_;
        request();
        return nowMs;
    }

    bool pending(void) const { return pending_ || networkPending_; }

    bool due(uint32_t nowMs, uint32_t minIntervalMs) const
    {
        return pending() && (!attempted_ || (uint32_t)(nowMs - lastAttemptMs_) >= minIntervalMs);
    }

    void noteAttempt(uint32_t nowMs, bool accepted)
    {
        attempted_ = true;
        lastAttemptMs_ = nowMs;
        if (accepted)
            pending_ = networkPending_ = false;
    }

  private:
    bool pending_ = false;
    bool networkPending_ = false;
    bool attempted_ = false;
    uint32_t lastAttemptMs_ = 0;
};

// Spread the first periodic refresh across nodes without adding an extra
// timer task, network traffic, wall-clock dependency or persistent state.
class HzPeriodicAnnouncements
{
  public:
    static constexpr uint32_t intervalMs = 15 * 60 * 1000;
    static constexpr uint32_t minIntervalMs = 5000;

    void tick(uint32_t nowMs, uint32_t node, HzDossierBeaconGate &dossier, HzDossierBeaconGate &wallet)
    {
        if (!node || node == UINT32_MAX) return;
        if (node != node_) {
            node_ = node;
            const uint32_t mixed = (node ^ (node >> 16)) * 2654435761u;
            const uint32_t advance = mixed % 60000u;
            walletBase_ = nowMs - advance;
            dossierBase_ = walletBase_ - 10000u;
        }
        if (nowMs - dossierBase_ >= intervalMs)
            dossierBase_ = dossier.requestPeriodic(nowMs, minIntervalMs);
        if (nowMs - walletBase_ >= intervalMs)
            walletBase_ = wallet.requestPeriodic(nowMs, minIntervalMs);
    }

  private:
    uint32_t node_ = 0;
    uint32_t dossierBase_ = 0;
    uint32_t walletBase_ = 0;
};
