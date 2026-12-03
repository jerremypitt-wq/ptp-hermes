#pragma once
#include <cstdint>
struct meshtastic_DeviceMetrics {
    bool has_battery_level = false;
    uint32_t battery_level = 0;
    bool has_voltage = false;
    float voltage = 0;
    bool has_channel_utilization = false;
    float channel_utilization = 0;
    bool has_air_util_tx = false;
    float air_util_tx = 0;
    bool has_uptime_seconds = false;
    uint32_t uptime_seconds = 0;
};
