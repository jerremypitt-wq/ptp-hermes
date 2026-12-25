#include "horizon/HzMeshRelay.h"

#include <cstring>
#include <limits>

namespace {
bool sameKey(const HzMeshRelayDetail::Key &a, const HzMeshRelayDetail::Key &b)
{
    return a.source == b.source && a.packetId == b.packetId;
}

HzMeshRelayDetail::Key keyOf(const HzRelayHeader &header)
{
    return {header.source, header.packetId};
}
} // namespace

HzMeshRelayCore::HzMeshRelayCore(uint32_t localNode, HzMeshRelayDetail::Entry *queue, size_t queueCapacity,
                                 HzMeshRelayDetail::Key *seen, size_t seenCapacity)
    : localNode_(localNode), queue_(queue), queueCapacity_(queueCapacity), seen_(seen), seenCapacity_(seenCapacity),
      configured_(localNode != 0 && localNode != UINT32_MAX && queueCapacity <= kMaxQueue &&
                  (queueCapacity == 0 || queue != nullptr) && seen && seenCapacity > 0 && seenCapacity <= kMaxSeen)
{
}

bool HzMeshRelayCore::observe(uint64_t nowMs)
{
    if (hasNow_ && nowMs < lastNow_)
        return false;
    lastNow_ = nowMs;
    hasNow_ = true;
    return true;
}

bool HzMeshRelayCore::hasKey(const HzMeshRelayDetail::Key &key) const
{
    // A queued entry remains protected even if its older seen key is pushed
    // out by newer entries while the radio is busy.
    for (size_t i = 0; i < count_; ++i)
        if (sameKey(keyOf(queue_[i].header), key))
            return true;
    for (size_t i = 0; i < seenCount_; ++i)
        if (sameKey(seen_[i], key))
            return true;
    return false;
}

void HzMeshRelayCore::forget(const HzMeshRelayDetail::Key &key)
{
    for (size_t i = 0; i < seenCount_; ++i) {
        if (sameKey(seen_[i], key)) {
            for (size_t j = i + 1; j < seenCount_; ++j)
                seen_[j - 1] = seen_[j];
            --seenCount_;
            return;
        }
    }
}

void HzMeshRelayCore::remember(const HzMeshRelayDetail::Key &key)
{
    // Preserve FIFO order even when a definitely rejected entry made a hole.
    // Refresh on successful/uncertain hand-off so a long-pending entry does
    // not immediately lose duplicate suppression after it leaves the queue.
    forget(key);
    if (seenCount_ == seenCapacity_) {
        for (size_t i = 1; i < seenCount_; ++i)
            seen_[i - 1] = seen_[i];
        --seenCount_;
    }
    seen_[seenCount_++] = key;
}

void HzMeshRelayCore::removeQueue(size_t index)
{
    for (size_t i = index + 1; i < count_; ++i)
        queue_[i - 1] = queue_[i];
    --count_;
    queue_[count_] = HzMeshRelayDetail::Entry{};
}

HzMeshRelayCore::Admission HzMeshRelayCore::receiveAuthenticated(const HzRelayFrame &frame, uint64_t nowMs,
                                                                 uint16_t jitterOffsetMs)
{
    if (!configured_)
        return Admission::InvalidConfiguration;
    const auto &h = frame.header;
    if (h.source == 0 || h.source == UINT32_MAX || h.destination == 0 || h.hopLimit > kMaxHops ||
        h.hops > h.hopLimit || !frame.bytes || frame.size == 0 || frame.size > kMaxBytes ||
        jitterOffsetMs > kJitterSpanMs)
        return Admission::Invalid;
    if (!observe(nowMs))
        return Admission::ClockError;
    if (h.source == localNode_)
        return Admission::Self;
    if (!h.relayAllowed)
        return Admission::NotRelayable;
    if (h.hops == h.hopLimit)
        return Admission::HopLimit;
    const auto key = keyOf(h);
    if (hasKey(key))
        return Admission::Duplicate;
    if (count_ == queueCapacity_)
        return Admission::Full;

    auto &entry = queue_[count_];
    // May also be an existing borrowed offer; memmove handles overlap.
    std::memmove(entry.bytes.data(), frame.bytes, frame.size);
    entry.header = h;
    entry.size = frame.size;
    entry.readySince = nowMs;
    entry.waitMs = static_cast<uint16_t>(kMinJitterMs + jitterOffsetMs);
    ++count_;
    remember(key);
    return Admission::Queued;
}

HzMeshRelayCore::Poll HzMeshRelayCore::poll(uint64_t nowMs, HzRelayOffer &offer)
{
    offer = HzRelayOffer{};
    if (!configured_)
        return Poll::InvalidConfiguration;
    if (!observe(nowMs))
        return Poll::ClockError;
    if (inFlight_) {
        // Preserve/recover the outstanding ticket if the caller polls again;
        // InFlight must never be interpreted as a second hand-off.
        offer.header = queue_[inFlightIndex_].header;
        ++offer.header.hops;
        offer.bytes = queue_[inFlightIndex_].bytes.data();
        offer.size = queue_[inFlightIndex_].size;
        offer.ticket = activeTicket_;
        return Poll::InFlight;
    }
    if (count_ == 0)
        return Poll::Empty;
    if ((hasTx_ && nowMs - lastTx_ < kRelayGapMs) || (hasBusy_ && nowMs - lastBusy_ < kBusyBackoffMs))
        return Poll::Waiting;

    size_t selected = count_;
    for (size_t i = 0; i < count_; ++i) {
        if (nowMs - queue_[i].readySince >= queue_[i].waitMs) {
            selected = i; // oldest eligible, without blocking a ready later entry
            break;
        }
    }
    if (selected == count_)
        return Poll::Waiting;
    if (nextTicket_ == std::numeric_limits<uint64_t>::max())
        return Poll::TokenExhausted;

    inFlight_ = true;
    inFlightIndex_ = selected;
    activeTicket_ = ++nextTicket_;
    offer.header = queue_[selected].header;
    ++offer.header.hops;
    offer.bytes = queue_[selected].bytes.data();
    offer.size = queue_[selected].size;
    offer.ticket = activeTicket_;
    return Poll::Ready;
}

HzMeshRelayCore::Finish HzMeshRelayCore::finish(uint64_t ticket, Outcome outcome, uint64_t nowMs)
{
    if (!configured_)
        return Finish::InvalidConfiguration;
    if (!inFlight_ || ticket == 0 || ticket != activeTicket_)
        return Finish::BadTicket;
    switch (outcome) {
    case Outcome::Accepted:
    case Outcome::Busy:
    case Outcome::Rejected:
    case Outcome::Uncertain:
        break;
    default:
        return Finish::BadOutcome;
    }
    if (!observe(nowMs))
        return Finish::ClockError;

    auto &entry = queue_[inFlightIndex_];
    const auto key = keyOf(entry.header);
    if (outcome == Outcome::Busy) {
        entry.readySince = nowMs;
        entry.waitMs = kBusyBackoffMs;
        lastBusy_ = nowMs;
        hasBusy_ = true;
    } else {
        if (outcome == Outcome::Rejected) {
            forget(key); // known not sent: allow a later reception to retry
        } else {
            remember(key); // possibly sent: suppress repeats and apply the gap
            lastTx_ = nowMs;
            hasTx_ = true;
        }
        removeQueue(inFlightIndex_);
    }
    inFlight_ = false;
    activeTicket_ = 0;
    return Finish::Done;
}
