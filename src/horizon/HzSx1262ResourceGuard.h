#pragma once

// This software-only experiment is subject to the same build isolation as RX.
#include "horizon/HzSx1262Rx.h"
#if defined(HORIZON_SX1262_RESOURCE_TEST_ONLY) && \
    (defined(ARDUINO) || defined(ARDUINO_ARCH_ESP32) || defined(ESP_PLATFORM))
#error "Resource serial fault injection is host-only"
#endif

// Numeric IDs must have one consistent meaning for every participating owner.
// SPI IDs identify the *physical controller*, not an Arduino SPIClass number;
// power IDs identify a declared shared power/control domain, not a GPIO number.
// This registry cannot discover aliases, GPIO validity or unregistered owners.
struct HzResourceKey {
    enum class Kind : uint8_t { Invalid, Gpio, SpiController, PowerDomain };
    static constexpr uint32_t kUnknown = UINT32_MAX;

    Kind kind = Kind::Invalid;
    uint32_t id = kUnknown;

    static constexpr HzResourceKey gpio(uint32_t id) { return {Kind::Gpio, id}; }
    static constexpr HzResourceKey spi(uint32_t id) { return {Kind::SpiController, id}; }
    static constexpr HzResourceKey power(uint32_t id) { return {Kind::PowerDomain, id}; }
};

// Fixed-size, exclusive, *cooperative* bookkeeping. It does not lock GPIO/SPI,
// set muxes, control power, serialize transactions or inspect hardware. All
// affected owners must participate using the same instance and physical IDs.
// Unknown owners, incorrect/incomplete IDs, another registry and direct I/O
// can bypass it. There is no shared-SPI or shared-reset mode yet.
//
// Single-thread/task only, never ISR-safe. The registry must outlive its claims
// and the RX adapter. A claim must outlive any adapter bound to it. Claim and
// registry destruction perform no I/O or implicit release: dropping a claim
// without releasing it leaves its slot occupied while the registry exists.
class HzExclusiveResources
{
  public:
    static constexpr size_t kMaxOwners = 8;
    static constexpr size_t kMaxKeysPerOwner = 16;

    enum class Acquire : uint8_t { Acquired, Invalid, AlreadyHeld, Conflict, Full, SerialExhausted };
    struct Conflict {
        bool found = false;
        HzResourceKey key{};
    };

    class Claim {
      public:
        Claim() = default;
        Claim(const Claim &) = delete;
        Claim &operator=(const Claim &) = delete;
        Claim(Claim &&) = delete;
        Claim &operator=(Claim &&) = delete;
        bool held() const { return registry_ != nullptr; }

      private:
        friend class HzExclusiveResources;
        HzExclusiveResources *registry_ = nullptr;
        uint32_t serial_ = 0;
        size_t slot_ = kMaxOwners;
    };

    HzExclusiveResources() = default;
    HzExclusiveResources(const HzExclusiveResources &) = delete;
    HzExclusiveResources &operator=(const HzExclusiveResources &) = delete;
    HzExclusiveResources(HzExclusiveResources &&) = delete;
    HzExclusiveResources &operator=(HzExclusiveResources &&) = delete;

    // Acquires all keys or none. Invalid/duplicate/unknown IDs, zero keys and
    // capacity overflow are rejected. On failure the claim is unchanged and
    // conflict is populated ONLY for Conflict. There is no I/O.
    Acquire acquire(Claim &claim, const HzResourceKey *keys, size_t count, Conflict &conflict);
    // Explicit bookkeeping release only. The caller must first make the
    // peripheral and its lines safe; this function cannot verify that.
    bool release(Claim &claim);

  private:
#if defined(HORIZON_SX1262_RESOURCE_TEST_ONLY)
    // Host-only fault injection for the otherwise unreachable serial boundary.
    friend struct HzResourceGuardTestAccess;
#endif
    struct Slot {
        HzResourceKey keys[kMaxKeysPerOwner]{};
        size_t count = 0;
        uint32_t serial = 0;
    };
    Slot slots_[kMaxOwners]{};
    uint32_t nextSerial_ = 1; // never reused or wrapped while this registry lives
    bool serialExhausted_ = false;
};

// No board defaults: every field describes a proposed setup, not verified
// wiring. The plan must include all affected physical resources; extra keys
// supplied at acquire() can represent additional muxes, GPIOs or power domains.
// The actual HAL, bus configuration, power routing and GPIO capabilities are
// NOT checked or changed. Both power modes require a declared domain ID.
struct HzSx1262ResourcePlan {
    enum class Power : uint8_t { Unspecified, ExternallyManaged, GpioControlled };
    // Caller assertion only: the registry cannot discover omitted owners.
    enum class Inventory : uint8_t { Unspecified, AssertedComplete };

    uint32_t cs = HzResourceKey::kUnknown;
    uint32_t dio1 = HzResourceKey::kUnknown;
    uint32_t reset = HzResourceKey::kUnknown;
    uint32_t busy = HzResourceKey::kUnknown;
    uint32_t sck = HzResourceKey::kUnknown;
    uint32_t miso = HzResourceKey::kUnknown;
    uint32_t mosi = HzResourceKey::kUnknown;
    uint32_t spiController = HzResourceKey::kUnknown;
    uint32_t powerDomain = HzResourceKey::kUnknown;
    Power power = Power::Unspecified;
    uint32_t powerGpio = HzResourceKey::kUnknown;
    Inventory inventory = Inventory::Unspecified;
};

class HzSx1262RadioLibRx;

// Holds a radio's exclusive software reservation. The adapter binds it for its
// entire lifetime, so normal release is denied even after stop() until the
// adapter is destroyed. If the adapter is destroyed after touching hardware
// without a subsequent successful standby return, the reservation is
// quarantined permanently for this registry's lifetime. This is conservative
// bookkeeping, not proof of the physical state or recovery. No reset, reboot,
// persistence or out-of-band owner is tracked.
class HzSx1262ResourceClaim
{
  public:
    enum class State : uint8_t { Empty, Held, Bound, Quarantined };
    enum class Release : uint8_t { Released, NotHeld, Bound, Quarantined, NotAcknowledged, RegistryError };
    enum class SafeToRelease : uint8_t { Unspecified, ExternallyMadeSafe };

    HzSx1262ResourceClaim() = default;
    HzSx1262ResourceClaim(const HzSx1262ResourceClaim &) = delete;
    HzSx1262ResourceClaim &operator=(const HzSx1262ResourceClaim &) = delete;
    HzSx1262ResourceClaim(HzSx1262ResourceClaim &&) = delete;
    HzSx1262ResourceClaim &operator=(HzSx1262ResourceClaim &&) = delete;

    HzExclusiveResources::Acquire acquire(HzExclusiveResources &registry, const HzSx1262ResourcePlan &plan,
                                           const HzResourceKey *extra, size_t extraCount,
                                           HzExclusiveResources::Conflict &conflict);
    // ExternallyMadeSafe is an explicit caller assertion, NOT a hardware test.
    // Successful standby alone does not detach SPI, deassert every line, turn
    // off power or prove that the chip really stopped. The caller must handle
    // and verify these before explicitly releasing the software reservation.
    Release release(SafeToRelease acknowledgement);
    State state() const { return state_; }
    const HzSx1262ResourcePlan &plan() const { return plan_; }

  private:
    friend class HzSx1262RadioLibRx;
    bool bind();
    void unbind(bool noIoOrStandbyReturnedSuccess);

    HzExclusiveResources::Claim claim_{};
    HzExclusiveResources *registry_ = nullptr;
    HzSx1262ResourcePlan plan_{};
    State state_ = State::Empty;
};
