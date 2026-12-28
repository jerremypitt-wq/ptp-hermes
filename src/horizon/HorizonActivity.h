#pragma once
#include <stdint.h>

// Updated by the TFT task. RAM only, unsigned deltas across counter wrap.
// These are completed iterations/operations, not CPU wakeups or flash sectors.
struct HorizonActivity {
    uint32_t loops = 0, sleepLoops = 0, sleepTouch = 0, wakes = 0;
    uint32_t batteryPolls = 0, clockWrites = 0, directoryWrites = 0, unchanged = 0;
    uint32_t presenceAccepted = 0;
};

inline HorizonActivity &horizonActivity()
{
    static HorizonActivity counters;
    return counters;
}
