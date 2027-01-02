#include "horizon/HzLoRaAirtime.h"

bool HzLoRaAirtime::estimateUs(const HzLoRaAirtimeParams &p, size_t length, uint64_t &resultUs)
{
    resultUs = 0;
    using Header = HzLoRaAirtimeParams::Header;
    using Switch = HzLoRaAirtimeParams::Switch;
    if ((p.bandwidthHz != 125000 && p.bandwidthHz != 250000 && p.bandwidthHz != 500000) ||
        p.spreadingFactor < 7 || p.spreadingFactor > 12 || p.codingRateDenominator < 5 ||
        p.codingRateDenominator > 8 || p.preambleSymbols == 0 || length == 0 || length > 255 ||
        (p.header != Header::Explicit && p.header != Header::Implicit) ||
        (p.crc != Switch::Off && p.crc != Switch::On) ||
        (p.lowDataRateOptimize != Switch::Off && p.lowDataRateOptimize != Switch::On))
        return false;

    // LoRa packet time, SF7..12: preamble + 4.25 + 8 base payload
    // symbols + ceil(max(bitCount, 0) / divisor) * coding-rate denominator.
    // Quarter-symbol units preserve the 4.25 exactly; no floating point is
    // used, and the final division rounds UP. At the validated maxima the
    // multiplication is well below UINT64_MAX (under 1.2e15).
    const int32_t bitCount = static_cast<int32_t>(8 * length) - 4 * p.spreadingFactor + 28 +
                             (p.crc == Switch::On ? 16 : 0) - (p.header == Header::Implicit ? 20 : 0);
    const uint32_t divisor = 4u * (p.spreadingFactor - (p.lowDataRateOptimize == Switch::On ? 2u : 0u));
    const uint32_t groups = bitCount > 0 ? (static_cast<uint32_t>(bitCount) + divisor - 1) / divisor : 0;
    const uint64_t quarterSymbols = 4ull * p.preambleSymbols + 17 + 4ull * 8 +
                                    4ull * groups * p.codingRateDenominator;
    const uint64_t numerator = quarterSymbols * (1ull << p.spreadingFactor) * 1000000ull;
    const uint64_t denominator = 4ull * p.bandwidthHz;
    resultUs = (numerator + denominator - 1) / denominator;
    return true;
}
