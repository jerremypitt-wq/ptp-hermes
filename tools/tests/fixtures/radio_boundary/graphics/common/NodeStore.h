#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include "meshtastic/mesh.pb.h"
#include "meshtastic/telemetry.pb.h"
#if defined(ARCH_ESP32) && !defined(IRAM_ATTR)
#error "Arduino.h must be included before NodeStore/LVGL on ESP32"
#endif
#ifndef MAX_NUM_NODES_VIEW
#define MAX_NUM_NODES_VIEW 250
#endif

// Упрощённый double; настоящие две реализации проверяются отдельно в
// check_radio_real_headers.sh. Он не моделирует реальный allocator/алгоритм.
enum class NodeSignalDisplayKind : uint8_t { None, Rssi, Hops };
enum class NodeMutationKind { Inserted, Updated, Removed, Unchanged };
struct NodeMutation { NodeMutationKind kind = NodeMutationKind::Unchanged; uint32_t id = 0; };
struct NodePosition {
    bool known = false;
    int32_t latitude = 0, longitude = 0, altitude = 0;
    uint32_t satellites = 0, precision = 0;
};
struct NodeRecord {
    struct User {
        char id[16]{};
        char long_name[40]{};
        char short_name[5]{};
        uint8_t macaddr[6]{};
        meshtastic_HardwareModel hw_model = meshtastic_HardwareModel_UNSET;
        meshtastic_Config_DeviceConfig_Role role = meshtastic_Config_DeviceConfig_Role_CLIENT;
        bool is_licensed = false;
        uint8_t publicKeySize = 0;
        uint32_t publicKeyHash = 0;
    } user;
    struct Metrics { uint32_t battery_level = 0; float voltage = 0, channel_utilization = 0, air_util_tx = 0; } deviceMetrics;
    NodePosition position;
    uint32_t lastHeard = 0;
    int32_t rssi = 0;
    float snr = 0;
    uint8_t channel = 0;
    int8_t hopsAway = -1;
    NodeSignalDisplayKind signalDisplay = NodeSignalDisplayKind::None;
    bool hasUser = false;
    bool hasKey = false;
    bool hasBadKey = false;
    bool viaMqtt = false;
    bool unmessagable = false;
    bool hasActiveChat = false;
    bool hasDeviceMetrics = false;
};

class NodeStore
{
  public:
    std::map<uint32_t, NodeRecord> entries;
    const NodeRecord *find(uint32_t node) const
    {
        auto it = entries.find(node);
        return it == entries.end() ? nullptr : &it->second;
    }
    const std::map<uint32_t, NodeRecord> &records() const { return entries; }
    size_t size() const { return entries.size(); }
    NodeMutation upsertUser(uint32_t id, uint8_t ch, uint32_t heard, const meshtastic_User &u, bool via)
    {
        bool inserted = !entries.count(id);
        NodeRecord &r = entries[id];
        uint32_t hash = 2166136261u;
        for (size_t i = 0; i < u.public_key.size; ++i) { hash ^= u.public_key.bytes[i]; hash *= 16777619u; }
        if (r.hasKey != (u.public_key.size != 0) ||
            (r.hasUser && (r.user.publicKeySize != u.public_key.size || r.user.publicKeyHash != hash)))
            r.hasBadKey = false;
        std::snprintf(r.user.id, sizeof(r.user.id), "%s", u.id);
        std::snprintf(r.user.long_name, sizeof(r.user.long_name), "%s", u.long_name);
        std::snprintf(r.user.short_name, sizeof(r.user.short_name), "%s", u.short_name);
        std::memcpy(r.user.macaddr, u.macaddr, sizeof(r.user.macaddr));
        r.user.hw_model = u.hw_model; r.user.role = u.role; r.user.is_licensed = u.is_licensed;
        r.user.publicKeySize = static_cast<uint8_t>(u.public_key.size); r.user.publicKeyHash = hash;
        r.hasUser = true; r.hasKey = u.public_key.size != 0;
        r.unmessagable = u.has_is_unmessagable && u.is_unmessagable; r.viaMqtt = via; r.lastHeard = heard;
        if (ch < 8) r.channel = ch;
        return {inserted ? NodeMutationKind::Inserted : NodeMutationKind::Updated, id};
    }
    NodeMutation upsertUnknown(uint32_t id, uint8_t ch, uint32_t heard, uint8_t role, bool hasKey, bool via)
    {
        bool inserted = !entries.count(id);
        NodeRecord &r = entries[id];
        r.user = {};
        std::snprintf(r.user.short_name, sizeof(r.user.short_name), "%04x", id & 0xffff);
        std::snprintf(r.user.long_name, sizeof(r.user.long_name), "Meshtastic %s", r.user.short_name);
        r.user.role = static_cast<meshtastic_Config_DeviceConfig_Role>(role);
        r.hasUser = false; r.hasKey = hasKey; r.hasBadKey = false; r.unmessagable = false; r.viaMqtt = via;
        if (inserted) { if (ch < 8) r.channel = ch; r.lastHeard = heard; }
        return {inserted ? NodeMutationKind::Inserted : NodeMutationKind::Updated, id};
    }
    NodeMutation updatePosition(uint32_t id, const NodePosition &p)
    {
        if (!entries.count(id) || !(p.latitude || p.longitude)) return {};
        entries[id].position = p; return {NodeMutationKind::Updated, id};
    }
    NodeMutation updateDeviceMetrics(uint32_t id, const meshtastic_DeviceMetrics &m)
    {
        if (!entries.count(id) || !(m.has_battery_level || m.has_voltage || m.has_channel_utilization || m.has_air_util_tx)) return {};
        auto &r = entries[id]; r.hasDeviceMetrics = true;
        if (m.has_battery_level) r.deviceMetrics.battery_level = m.battery_level;
        if (m.has_voltage) r.deviceMetrics.voltage = m.voltage;
        if (m.has_channel_utilization) r.deviceMetrics.channel_utilization = m.channel_utilization;
        if (m.has_air_util_tx) r.deviceMetrics.air_util_tx = m.air_util_tx;
        return {NodeMutationKind::Updated, id};
    }
    NodeMutation updateSignal(uint32_t id, int32_t rssi, float snr)
    {
        if (!entries.count(id)) return {};
        auto &r = entries[id]; r.rssi = rssi; r.snr = snr; r.hopsAway = 0; r.signalDisplay = NodeSignalDisplayKind::Rssi;
        return {NodeMutationKind::Updated, id};
    }
    NodeMutation updateHops(uint32_t id, int8_t hops)
    {
        if (!entries.count(id)) return {};
        entries[id].hopsAway = hops; entries[id].signalDisplay = NodeSignalDisplayKind::Hops;
        return {NodeMutationKind::Updated, id};
    }
    NodeMutation updateLastHeard(uint32_t id, uint32_t now)
    {
        if (!entries.count(id)) return {};
        entries[id].lastHeard = now; return {NodeMutationKind::Updated, id};
    }
    NodeMutation markBadKey(uint32_t id) { if (!entries.count(id)) return {}; entries[id].hasBadKey = true; return {NodeMutationKind::Updated, id}; }
    NodeMutation setActiveChat(uint32_t id, bool active) { if (!entries.count(id)) return {}; entries[id].hasActiveChat = active; return {NodeMutationKind::Updated, id}; }
    NodeMutation remove(uint32_t id) { return {entries.erase(id) ? NodeMutationKind::Removed : NodeMutationKind::Unchanged, id}; }
    uint32_t selectPurgeCandidate(uint32_t incoming, uint32_t own, uint32_t) const
    {
        if (entries.size() <= 1) return 0;
        for (const auto &kv : entries)
            if (kv.first != incoming && kv.first != own && !kv.second.hasActiveChat) return kv.first;
        return 0;
    }
};
