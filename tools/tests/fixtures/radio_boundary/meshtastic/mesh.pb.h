#pragma once
#include <cstddef>
#include <cstdint>

// Минимальные тестовые типы, не реализация protobuf и не формат эфира.
constexpr size_t meshtastic_Constants_DATA_PAYLOAD_LEN = 233;
#define meshtastic_MeshPacket_decoded_tag 4
#define meshtastic_MeshPacket_encrypted_tag 5
#define meshtastic_MeshPacket_pki_encrypted_tag 17
enum meshtastic_PortNum { meshtastic_PortNum_TEXT_MESSAGE_APP = 1, meshtastic_PortNum_POSITION_APP = 3, meshtastic_PortNum_PRIVATE_APP = 256 };
enum meshtastic_HardwareModel { meshtastic_HardwareModel_UNSET = 0, TestHardware = 1, TestHardwareMax = 255 };
enum meshtastic_Config_DeviceConfig_Role {
    meshtastic_Config_DeviceConfig_Role_CLIENT = 0, TestRole = 1, TestRoleThree = 3, TestRoleUnknown = 15
};
#define _meshtastic_HardwareModel_MAX TestHardwareMax
#define _meshtastic_Config_DeviceConfig_Role_MAX TestRoleUnknown
struct meshtastic_User {
    char id[16]{};
    char long_name[40]{};
    char short_name[5]{};
    uint8_t macaddr[6]{};
    meshtastic_HardwareModel hw_model = meshtastic_HardwareModel_UNSET;
    bool is_licensed = false;
    meshtastic_Config_DeviceConfig_Role role = meshtastic_Config_DeviceConfig_Role_CLIENT;
    struct { size_t size = 0; uint8_t bytes[32]{}; } public_key;
    bool has_is_unmessagable = false;
    bool is_unmessagable = false;
};
#define meshtastic_User_init_default {}
struct meshtastic_MeshPacket {
    struct { size_t size = 0; uint8_t bytes[32]{}; } public_key;
    uint32_t from = 0, to = 0, channel = 0, rx_time = 0, id = 0;
    int which_payload_variant = 0;
    bool pki_encrypted = false;
    bool xeddsa_signed = false;
    struct {
        meshtastic_PortNum portnum = meshtastic_PortNum_TEXT_MESSAGE_APP;
        struct { size_t size = 0; uint8_t bytes[16]{}; } payload;
    } decoded;
};

struct meshtastic_NodeInfoLite_public_key_t {
    size_t size = 0;
    uint8_t bytes[32]{};
};
