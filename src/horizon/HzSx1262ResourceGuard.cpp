// Not compiled into existing firmware or the radio-free probe.
#if defined(HORIZON_SX1262_RX_EXPERIMENT)
#include "horizon/HzSx1262ResourceGuard.h"

namespace {
bool validKey(const HzResourceKey &key)
{
    if (key.id == HzResourceKey::kUnknown)
        return false;
    switch (key.kind) {
    case HzResourceKey::Kind::Gpio:
    case HzResourceKey::Kind::SpiController:
    case HzResourceKey::Kind::PowerDomain:
        return true;
    default:
        return false;
    }
}

bool sameKey(const HzResourceKey &a, const HzResourceKey &b)
{
    return a.kind == b.kind && a.id == b.id;
}
} // namespace

HzExclusiveResources::Acquire HzExclusiveResources::acquire(Claim &claim, const HzResourceKey *keys,
                                                              size_t count, Conflict &conflict)
{
    conflict = Conflict{};
    if (claim.held())
        return Acquire::AlreadyHeld;
    if (!keys || count == 0 || count > kMaxKeysPerOwner)
        return Acquire::Invalid;

    // Check the entire request before looking for conflicts or claiming a slot.
    for (size_t i = 0; i < count; ++i) {
        if (!validKey(keys[i]))
            return Acquire::Invalid;
        for (size_t j = 0; j < i; ++j)
            if (sameKey(keys[i], keys[j]))
                return Acquire::Invalid;
    }

    for (size_t i = 0; i < count; ++i) {
        for (const Slot &slot : slots_) {
            for (size_t j = 0; j < slot.count; ++j) {
                if (sameKey(keys[i], slot.keys[j])) {
                    conflict.found = true;
                    conflict.key = keys[i];
                    return Acquire::Conflict;
                }
            }
        }
    }

    size_t free = kMaxOwners;
    for (size_t i = 0; i < kMaxOwners; ++i) {
        if (slots_[i].count == 0) {
            free = i;
            break;
        }
    }
    if (free == kMaxOwners)
        return Acquire::Full;
    if (serialExhausted_)
        return Acquire::SerialExhausted;

    Slot &slot = slots_[free];
    for (size_t i = 0; i < count; ++i)
        slot.keys[i] = keys[i];
    slot.count = count;
    slot.serial = nextSerial_;
    claim.registry_ = this;
    claim.slot_ = free;
    claim.serial_ = nextSerial_;
    if (nextSerial_ == UINT32_MAX)
        serialExhausted_ = true;
    else
        ++nextSerial_;
    return Acquire::Acquired;
}

bool HzExclusiveResources::release(Claim &claim)
{
    if (claim.registry_ != this || claim.slot_ >= kMaxOwners)
        return false;
    Slot &slot = slots_[claim.slot_];
    if (slot.count == 0 || slot.serial != claim.serial_ || claim.serial_ == 0)
        return false;
    slot = Slot{};
    claim.registry_ = nullptr;
    claim.slot_ = kMaxOwners;
    claim.serial_ = 0;
    return true;
}

HzExclusiveResources::Acquire HzSx1262ResourceClaim::acquire(HzExclusiveResources &registry,
                                                             const HzSx1262ResourcePlan &plan,
                                                             const HzResourceKey *extra, size_t extraCount,
                                                             HzExclusiveResources::Conflict &conflict)
{
    conflict = HzExclusiveResources::Conflict{};
    if (state_ != State::Empty)
        return HzExclusiveResources::Acquire::AlreadyHeld;
    if ((extraCount && !extra) || extraCount > HzExclusiveResources::kMaxKeysPerOwner - 9)
        return HzExclusiveResources::Acquire::Invalid;
    if (plan.inventory != HzSx1262ResourcePlan::Inventory::AssertedComplete)
        return HzExclusiveResources::Acquire::Invalid;
    if (plan.power != HzSx1262ResourcePlan::Power::ExternallyManaged &&
        plan.power != HzSx1262ResourcePlan::Power::GpioControlled)
        return HzExclusiveResources::Acquire::Invalid;
    if ((plan.power == HzSx1262ResourcePlan::Power::ExternallyManaged &&
         plan.powerGpio != HzResourceKey::kUnknown) ||
        (plan.power == HzSx1262ResourcePlan::Power::GpioControlled &&
         plan.powerGpio == HzResourceKey::kUnknown))
        return HzExclusiveResources::Acquire::Invalid;

    HzResourceKey keys[HzExclusiveResources::kMaxKeysPerOwner] = {
        HzResourceKey::gpio(plan.cs), HzResourceKey::gpio(plan.dio1), HzResourceKey::gpio(plan.reset),
        HzResourceKey::gpio(plan.busy), HzResourceKey::gpio(plan.sck), HzResourceKey::gpio(plan.miso),
        HzResourceKey::gpio(plan.mosi), HzResourceKey::spi(plan.spiController), HzResourceKey::power(plan.powerDomain)
    };
    size_t count = 9;
    if (plan.power == HzSx1262ResourcePlan::Power::GpioControlled)
        keys[count++] = HzResourceKey::gpio(plan.powerGpio);
    if (extraCount > HzExclusiveResources::kMaxKeysPerOwner - count)
        return HzExclusiveResources::Acquire::Invalid;
    for (size_t i = 0; i < extraCount; ++i)
        keys[count++] = extra[i];

    const auto result = registry.acquire(claim_, keys, count, conflict);
    if (result == HzExclusiveResources::Acquire::Acquired) {
        registry_ = &registry;
        plan_ = plan;
        state_ = State::Held;
    }
    return result;
}

HzSx1262ResourceClaim::Release HzSx1262ResourceClaim::release(SafeToRelease acknowledgement)
{
    if (state_ == State::Empty)
        return Release::NotHeld;
    if (state_ == State::Bound)
        return Release::Bound;
    if (state_ == State::Quarantined)
        return Release::Quarantined;
    if (acknowledgement != SafeToRelease::ExternallyMadeSafe)
        return Release::NotAcknowledged;
    if (!registry_ || !registry_->release(claim_))
        return Release::RegistryError;
    registry_ = nullptr;
    plan_ = HzSx1262ResourcePlan{};
    state_ = State::Empty;
    return Release::Released;
}

bool HzSx1262ResourceClaim::bind()
{
    if (state_ != State::Held || !registry_ || !claim_.held())
        return false;
    state_ = State::Bound;
    return true;
}

void HzSx1262ResourceClaim::unbind(bool noIoOrStandbyReturnedSuccess)
{
    if (state_ == State::Bound)
        state_ = noIoOrStandbyReturnedSuccess ? State::Held : State::Quarantined;
}
#endif // HORIZON_SX1262_RX_EXPERIMENT
