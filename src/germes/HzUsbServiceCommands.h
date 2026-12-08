#pragma once

// Pure HZSC/2 command validation and response construction. Hardware effects
// (LittleFS writes and ROM reboot) are deliberately performed by the caller.
#include "HzUsbServiceProtocol.h"
#include "HzDossierProfileBundle.h"
#include <stdio.h>
#include <string.h>

namespace HzUsbServiceCommands {
using namespace HzUsbServiceProtocol;

static const uint16_t CMD_HELLO = 0x0001;
static const uint16_t CMD_IDENTIFY = 0x0002;
static const uint16_t CMD_GET_STATUS = 0x0003;
static const uint16_t CMD_SET_PROFILE_BEGIN = 0x0010;
static const uint16_t CMD_SET_PROFILE_CHUNK = 0x0011;
static const uint16_t CMD_SET_PROFILE_COMMIT = 0x0012;
static const uint16_t CMD_SET_RANK_PERMISSIONS = 0x0013;
static const uint16_t CMD_ENTER_ROM_BOOT = 0x0031;

static const uint16_t STATUS_OK = 0;
static const uint16_t STATUS_UNSUPPORTED = 1;
static const uint16_t STATUS_BAD_REQUEST = 2;
static const uint16_t STATUS_BUSY = 3;
static const uint16_t STATUS_INVALID_STATE = 4;
static const uint16_t STATUS_STORAGE_ERROR = 5;
static const uint16_t STATUS_VERSION_MISMATCH = 8;

struct Context {
    const char *panel;
    const char *version;
    uint32_t uptimeMs;
    uint32_t freeHeap;
    bool negotiated;
    uint32_t profileExpectedSize;
    uint32_t profileExpectedCrc;
    uint32_t profileReceived;
    uint32_t profileLastChunkOffset;
    uint32_t profileLastChunkLength;
    bool profileTransferActive;
    uint8_t profileBytes[HzDossierProfileBundle::MAX_BYTES];

    Context()
        : panel("unknown"), version("unknown"), uptimeMs(0), freeHeap(0),
          negotiated(false), profileExpectedSize(0), profileExpectedCrc(0),
          profileReceived(0), profileLastChunkOffset(0), profileLastChunkLength(0),
          profileTransferActive(false)
    {
        memset(profileBytes, 0, sizeof(profileBytes));
    }
};

struct Result {
    bool writeRankPermissions;
    bool applyProfileBundle;
    bool enterRomBoot;
    uint8_t rankPermissions[4];

    Result() : writeRankPermissions(false), applyProfileBundle(false), enterRomBoot(false)
    {
        memset(rankPermissions, 0, sizeof(rankPermissions));
    }
};

inline void setStatusCode(Frame &response, uint16_t status)
{
    response.payload[0] = static_cast<uint8_t>(status & 0xFFu);
    response.payload[1] = static_cast<uint8_t>((status >> 8) & 0xFFu);
}

inline void setStatus(Frame &response, uint16_t status)
{
    setStatusCode(response, status);
    response.payloadLength = 2;
}

inline uint16_t responseStatus(const Frame &response)
{
    if (response.kind != RESPONSE || response.payloadLength < 2)
        return 0xFFFFu;
    return read16(response.payload);
}

inline bool setJsonPayload(Frame &response, const char *json)
{
    if (!json)
        return false;
    const size_t length = strlen(json);
    if (length > MAX_PAYLOAD - 2)
        return false;
    memcpy(response.payload + 2, json, length);
    response.payloadLength = static_cast<uint16_t>(length + 2);
    return true;
}

// Returns false only for non-request frames. Every valid request receives a
// correlated response, including malformed, unsupported and pre-HELLO calls.
inline bool dispatch(const Frame &request, Frame &response,
                     Context &context, Result &result)
{
    result = Result();
    if (request.kind != REQUEST || request.sequence == 0)
        return false;

    response.kind = RESPONSE;
    response.command = request.command;
    response.sequence = request.sequence;
    response.payloadLength = 2;
    setStatus(response, STATUS_BAD_REQUEST);

    if (request.payloadLength > MAX_PAYLOAD)
        return true;

    if (request.command == CMD_HELLO) {
        context.negotiated = false;
        if (request.payloadLength != 3 || request.payload[0] != VERSION) {
            setStatus(response, STATUS_VERSION_MISMATCH);
            return true;
        }
        const uint16_t requestedLimit = read16(request.payload + 1);
        if (requestedLimit == 0 || requestedLimit > MAX_PAYLOAD) {
            setStatus(response, STATUS_BAD_REQUEST);
            return true;
        }
        context.negotiated = true;
        setStatus(response, STATUS_OK);
        response.payload[2] = VERSION;
        write16(response.payload + 3, requestedLimit);
        response.payloadLength = 5;
        return true;
    }

    if (!context.negotiated) {
        setStatus(response, STATUS_INVALID_STATE);
        return true;
    }

    if (request.command == CMD_IDENTIFY) {
        if (request.payloadLength != 0) {
            setStatus(response, STATUS_BAD_REQUEST);
            return true;
        }
        char json[192];
        const int length = snprintf(json, sizeof(json),
                                    "{\"panel\":\"%s\",\"version\":\"%s\","
                                    "\"chip\":\"esp32s3\",\"board\":\"elecrow-adv-%s\"}",
                                    context.panel ? context.panel : "unknown",
                                    context.version ? context.version : "unknown",
                                    context.panel ? context.panel : "unknown");
        if (length < 0 || static_cast<size_t>(length) >= sizeof(json) ||
            !setJsonPayload(response, json))
            setStatus(response, STATUS_BAD_REQUEST);
        else
            setStatusCode(response, STATUS_OK);
        return true;
    }

    if (request.command == CMD_GET_STATUS) {
        if (request.payloadLength != 0) {
            setStatus(response, STATUS_BAD_REQUEST);
            return true;
        }
        char json[96];
        const int length = snprintf(json, sizeof(json),
                                    "{\"uptimeMs\":%lu,\"freeHeap\":%lu}",
                                    static_cast<unsigned long>(context.uptimeMs),
                                    static_cast<unsigned long>(context.freeHeap));
        if (length < 0 || static_cast<size_t>(length) >= sizeof(json) ||
            !setJsonPayload(response, json))
            setStatus(response, STATUS_BAD_REQUEST);
        else
            setStatusCode(response, STATUS_OK);
        return true;
    }

    if (request.command == CMD_SET_PROFILE_BEGIN) {
        if (request.payloadLength != 8) {
            setStatus(response, STATUS_BAD_REQUEST);
            return true;
        }
        const uint32_t total = read32(request.payload);
        if (total < 10 || total > HzDossierProfileBundle::MAX_BYTES) {
            setStatus(response, STATUS_BAD_REQUEST);
            return true;
        }
        context.profileExpectedSize = total;
        context.profileExpectedCrc = read32(request.payload + 4);
        context.profileReceived = 0;
        context.profileLastChunkOffset = 0;
        context.profileLastChunkLength = 0;
        context.profileTransferActive = true;
        setStatus(response, STATUS_OK);
        return true;
    }

    if (request.command == CMD_SET_PROFILE_CHUNK) {
        if (!context.profileTransferActive || request.payloadLength <= 4) {
            setStatus(response, STATUS_INVALID_STATE);
            return true;
        }
        const uint32_t offset = read32(request.payload);
        const uint32_t count = request.payloadLength - 4;
        if (offset > context.profileExpectedSize ||
            count > context.profileExpectedSize - offset) {
            setStatus(response, STATUS_BAD_REQUEST);
            return true;
        }
        // A byte-identical retransmission of an already accepted whole chunk
        // is safe; partial overlaps and out-of-order data are rejected.
        if (offset < context.profileReceived) {
            if (offset == context.profileLastChunkOffset &&
                count == context.profileLastChunkLength &&
                memcmp(context.profileBytes + offset, request.payload + 4, count) == 0) {
                setStatus(response, STATUS_OK);
            } else {
                setStatus(response, STATUS_BAD_REQUEST);
            }
            return true;
        }
        if (offset != context.profileReceived) {
            setStatus(response, STATUS_BAD_REQUEST);
            return true;
        }
        memcpy(context.profileBytes + offset, request.payload + 4, count);
        context.profileLastChunkOffset = offset;
        context.profileLastChunkLength = count;
        context.profileReceived += count;
        setStatus(response, STATUS_OK);
        return true;
    }

    if (request.command == CMD_SET_PROFILE_COMMIT) {
        if (request.payloadLength != 0 || !context.profileTransferActive) {
            setStatus(response, STATUS_INVALID_STATE);
            return true;
        }
        if (context.profileReceived != context.profileExpectedSize ||
            crc32(0, 0, context.profileBytes, context.profileExpectedSize) !=
                context.profileExpectedCrc) {
            setStatus(response, STATUS_BAD_REQUEST);
            return true;
        }
        static HzDossierProfileBundle::Bundle parsed;
        if (!HzDossierProfileBundle::parse(context.profileBytes,
                                            context.profileExpectedSize, parsed)) {
            setStatus(response, STATUS_BAD_REQUEST);
            return true;
        }
        result.applyProfileBundle = true;
        setStatus(response, STATUS_OK);
        return true;
    }

    if (request.command == CMD_SET_RANK_PERMISSIONS) {
        if (request.payloadLength != 4) {
            setStatus(response, STATUS_BAD_REQUEST);
            return true;
        }
        for (size_t i = 0; i < 4; ++i) {
            if (request.payload[i] > 0x0F) {
                setStatus(response, STATUS_BAD_REQUEST);
                return true;
            }
        }
        memcpy(result.rankPermissions, request.payload, 4);
        result.writeRankPermissions = true;
        setStatus(response, STATUS_OK);
        return true;
    }

    if (request.command == CMD_ENTER_ROM_BOOT) {
        if (request.payloadLength != 0) {
            setStatus(response, STATUS_BAD_REQUEST);
            return true;
        }
        result.enterRomBoot = true;
        setStatus(response, STATUS_OK);
        return true;
    }

    setStatus(response, STATUS_UNSUPPORTED);
    return true;
}

inline void finishProfileCommit(Context &context, bool success)
{
    if (success) {
        context.profileTransferActive = false;
        context.profileExpectedSize = 0;
        context.profileExpectedCrc = 0;
        context.profileReceived = 0;
        context.profileLastChunkOffset = 0;
        context.profileLastChunkLength = 0;
    }
}

} // namespace HzUsbServiceCommands
