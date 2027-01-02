#pragma once

#include <stddef.h>
#include <stdint.h>

// Mathematical LoRa packet parameters, NOT a radio configuration or wire
// format. Every value must eventually match the actual programmed modem.
// No default frequency, regional rule or cryptographic overhead is implied.
struct HzLoRaAirtimeParams {
    enum class Header : uint8_t { Unspecified, Explicit, Implicit };
    enum class Switch : uint8_t { Unspecified, Off, On };
    uint32_t bandwidthHz = 0;         // calculation subset: 125000, 250000, 500000
    uint8_t spreadingFactor = 0;      // subset: 7..12
    uint8_t codingRateDenominator = 0; // 5..8 means standard 4/5..4/8 (short interleaving)
    uint16_t preambleSymbols = 0;     // 1..65535; mathematical input, not HW validation
    Header header = Header::Unspecified;
    Switch crc = Switch::Unspecified;
    Switch lowDataRateOptimize = Switch::Unspecified;
};

class HzLoRaAirtime
{
  public:
    // Computes the theoretical LoRa packet time in whole microseconds,
    // rounding UP. length is the ENTIRE physical packet payload, including
    // all codec headers, tags and other encoded bytes, not just app text.
    // Supported length: 1..255. Unsupported/invalid input returns false and
    // clears resultUs. SF5/SF6, other bandwidths, long interleaving and
    // non-LoRa modes are NOT supported. This does not check the legal or
    // actual device settings.
    //
    // Preamble, CRC, header mode, LDRO and encoded length must be explicitly
    // set and must match hardware; unspecified/invalid options are rejected.
    // The caller must add any calibrated conservative margin (oscillator,
    // ramp, driver timing, etc.) with checked arithmetic before budgeting.
    // This formula is not a measured physical upper bound or a regulatory
    // authorization; it cannot prevent a misconfigured transmitter.
    static bool estimateUs(const HzLoRaAirtimeParams &params, size_t length, uint64_t &resultUs);
};
