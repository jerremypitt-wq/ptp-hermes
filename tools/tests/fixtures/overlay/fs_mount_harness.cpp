// Compile the actual FSCommon.h macro with an ESP-shaped host double.
// This checks the argument, not the behaviour of Arduino/ESP LittleFS.
#include <cassert>
#define ARCH_ESP32 1
#include "FSCommon.h"

int main()
{
    assert(!FSBegin()); // the double models a mount failure
    assert(LittleFS.mountCalls == 1);
    assert(LittleFS.autoFormatCalls == EXPECT_AUTOFORMAT);
}
