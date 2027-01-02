// Build-only diagnostic. It does not construct a radio, HAL or pin mapping,
// initialize peripherals, receive, transmit, or touch the application's data.
#if defined(HORIZON_NATIVE_RX_COMPILE_ONLY)
#if !defined(HORIZON_SX1262_RX_EXPERIMENT)
#error "RX compile-only probe requires the experimental RX flag"
#endif

#include <Arduino.h>
#include <type_traits>
#include "horizon/HzSx1262RadioLibRx.h"

static_assert(!std::is_copy_constructible<HzSx1262RadioLibRx>::value, "radio adapter must have one owner");
static_assert(!std::is_copy_constructible<HzSx1262Rx>::value, "RX state machine must have one owner");
static_assert(!std::is_copy_constructible<HzExclusiveResources>::value, "registry must have one identity");
static_assert(!std::is_copy_constructible<HzSx1262ResourceClaim>::value, "radio claim must have one identity");
static_assert(sizeof(HzSx1262RxPacket::bytes) == 255, "RX payload bound changed");

void setup()
{
    // A deliberately empty plan exercises the software rejection path in the
    // target link without assigning pins, creating a HAL or touching a radio.
    HzExclusiveResources registry;
    HzSx1262ResourceClaim claim;
    HzExclusiveResources::Conflict conflict;
    const auto result = claim.acquire(registry, HzSx1262ResourcePlan{}, nullptr, 0, conflict);
    const bool refused = result == HzExclusiveResources::Acquire::Invalid &&
                         claim.state() == HzSx1262ResourceClaim::State::Empty && !conflict.found;
    Serial.begin(115200);
    Serial.printf("HORIZON RX COMPILE CHECK ONLY; NO RADIO OBJECT, NO UI, NO DATA; DO NOT FLASH; %s\n",
                  refused ? "EMPTY PLAN REFUSED" : "RESOURCE GUARD ERROR");
}

void loop()
{
    delay(1000);
}
#endif // HORIZON_NATIVE_RX_COMPILE_ONLY
