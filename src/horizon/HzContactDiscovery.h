#pragma once
#include "horizon/HzDossierIdentity.h"

// One broadcast query can introduce its sender to all nearby panels.
// Replies carry the same stable identity. Neither frame is a chat message,
// a clock correction, a proof of identity or a wallet advertisement.
class HzContactDiscovery {
  public:
    static constexpr size_t header = 5;
    static constexpr size_t capacity = header + HzDossierIdentity::kPayloadMax + 1;
    static constexpr uint32_t cooldownMs = 30000;
    static constexpr uint32_t replyGapMs = 20000;
    // Allow the previous reply guard, a 1..129 s slot, 5 s of backpressure
    // and transport latency. Listening is passive, not a radio polling loop.
    static constexpr uint32_t listenMs = 165000;

    static bool matches(const uint8_t *p, size_t n) {
        return p && n >= header && !memcmp(p, "HZC", 3) && (p[3] == 'Q' || p[3] == 'R');
    }
    static size_t encode(uint8_t (&buf)[capacity], bool query, const char *rank, const char *group, const char *call) {
        memcpy(buf, query ? "HZCQ" : "HZCR", 4);
        buf[4] = 1;
        char *text = reinterpret_cast<char *>(buf + header);
        if (!HzDossierIdentity::encode(text, capacity - header, rank, group, 0, call)) return 0;
        return header + strlen(text);
    }
    static bool decode(const uint8_t *p, size_t n, HzDossierIdentity::Beacon &result) {
        if (!matches(p,n) || p[4] != 1 || n <= header || n >= capacity || memchr(p + header, 0, n - header))
            return false;
        char text[HzDossierIdentity::kPayloadMax + 1];
        memcpy(text, p + header, n - header);
        text[n - header] = 0;
        return HzDossierIdentity::decode(text, result) && result.epoch == 0;
    }

    bool active() const { return asked || pending || limited || failed; }
    bool cooling(uint32_t now) const {
        return (asked && now - requestedAt < cooldownMs) || (failed && now - failedAt < 2000u);
    }
    bool listening(uint32_t now, uint8_t ch) const {
        return asked && ch == requestedChannel && now - requestedAt < listenMs;
    }
    void requestResult(uint32_t now, uint8_t ch, bool ok) {
        failed = !ok;
        if (!ok) { failedAt = now; return; }
        requestedChannel = ch;
        requestedAt = now;
        asked = true;
        covered();
    }
    bool awaitingReply(uint32_t now, uint8_t ch) const {
        return pending && ch == responseChannel && int32_t(now - expires) < 0;
    }
    void schedule(uint32_t now, uint8_t ch, uint32_t own, uint32_t peer, uint32_t nearby) {
        // Only a *future* broadcast can cover another listener. After an
        // earlier attempt reserve one new slot beyond the rate limit.
        if (awaitingReply(now, ch)) return;
        const uint32_t elapsed = now - lastAttempt;
        const uint32_t guard = limited && elapsed < replyGapMs ? replyGapMs - elapsed : 0;
        // Scale the spread with observed activity. Vary it across requests
        // so the same pair does not always collide on the next search.
        const uint32_t spread = nearby <= 7 ? 14000u : nearby >= 64 ? 128000u : nearby * 2000u;
        uint32_t mixed = (own * 2654435761u) ^ (peer * 2246822519u) ^ now;
        mixed = (mixed ^ (mixed >> 16)) * 0x7feb352du;
        mixed ^= mixed >> 15;
        pending = true;
        responseChannel = ch;
        next = now + guard + 1000u + mixed % spread;
        expires = next + 5000u;
    }
    void covered() { pending = false; }
    void attempted(uint32_t now) {
        pending = false;
        limited = true;
        lastAttempt = now;
    }
    bool due(uint32_t now, uint8_t ch) {
        if (asked && !listening(now, ch)) asked = false;
        if (failed && now - failedAt >= 2000u) failed = false;
        if (limited && now - lastAttempt >= replyGapMs) limited = false;
        if (!awaitingReply(now, ch)) pending = false;
        if (!pending || int32_t(now - next) < 0) return false;
        next = now + 500;
        return true;
    }

  private:
    uint32_t requestedAt=0, lastAttempt=0, failedAt=0, next=0, expires=0;
    uint8_t requestedChannel=0, responseChannel=0;
    bool asked=false, limited=false, pending=false, failed=false;
};
