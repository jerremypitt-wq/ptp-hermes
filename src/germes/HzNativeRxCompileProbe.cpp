// Build-only diagnostic. It does not construct a radio, HAL or pin mapping,
// initialize peripherals, receive, transmit, or touch the application's data.
#if defined(GERMES_NATIVE_RX_COMPILE_ONLY)
#if !defined(GERMES_SX1262_RX_EXPERIMENT)
#error "RX compile-only probe requires the experimental RX flag"
#endif

#include <Arduino.h>
#include <type_traits>
#include "germes/HzSx1262RadioLibRx.h"

static_assert(!std::is_copy_constructible<HzSx1262RadioLibRx>::value, "radio adapter must have one owner");
static_assert(!std::is_copy_constructible<HzSx1262Rx>::value, "RX state machine must have one owner");
static_assert(sizeof(HzSx1262RxPacket::bytes) == 255, "RX payload bound changed");

void setup()
{
    Serial.begin(115200);
    Serial.printf("GERMES RX COMPILE CHECK ONLY; NO RADIO OBJECT, NO UI, NO DATA; DO NOT FLASH\n");
}

void loop()
{
    delay(1000);
}
#endif // GERMES_NATIVE_RX_COMPILE_ONLY
