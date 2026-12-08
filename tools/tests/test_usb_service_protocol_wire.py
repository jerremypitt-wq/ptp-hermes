#!/usr/bin/env python3
"""Compile and exercise the firmware HZSC/2 frame codec and bounded parser."""
import os
import shutil
import subprocess
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
COMPILER = shutil.which("g++") or shutil.which("clang++")
if not COMPILER:
    print("SKIP: no C++ compiler available")
    raise SystemExit(0)

SOURCE = r"""
#include <cassert>
#include <cstdint>
#include <cstring>
#include "src/germes/HzUsbServiceProtocol.h"
#include "src/germes/HzUsbServiceCommands.h"

using namespace HzUsbServiceProtocol;

static void makeFrame(Frame &frame, uint8_t kind, uint16_t command,
                      uint16_t sequence, const uint8_t *payload, size_t length)
{
    frame = Frame{};
    frame.kind = kind;
    frame.command = command;
    frame.sequence = sequence;
    frame.payloadLength = static_cast<uint16_t>(length);
    if (length)
        memcpy(frame.payload, payload, length);
}

int main()
{
    // Independent golden vector: CRC32 over header[4..11] + "hi".
    const uint8_t expected[] = {
        0x48,0x5a,0x53,0x43,0x02,0x01,0x01,0x00,0x01,0x00,0x02,0x00,
        0x68,0x69,0xeb,0x8f,0xb1,0xc4
    };
    Frame source;
    const uint8_t hi[] = {'h','i'};
    makeFrame(source, REQUEST, 0x0001, 0x0001, hi, sizeof(hi));
    uint8_t wire[MAX_FRAME_SIZE] = {};
    const size_t wireSize = encode(source, wire, sizeof(wire));
    assert(wireSize == sizeof(expected));
    assert(memcmp(wire, expected, sizeof(expected)) == 0);

    Frame decoded;
    assert(decode(wire, wireSize, decoded));
    assert(decoded.kind == REQUEST && decoded.command == 1 && decoded.sequence == 1);
    assert(decoded.payloadLength == 2 && memcmp(decoded.payload, "hi", 2) == 0);

    // Every malformed field and CRC must be rejected.
    uint8_t broken[MAX_FRAME_SIZE];
    memcpy(broken, wire, wireSize);
    broken[0] ^= 1;
    assert(!decode(broken, wireSize, decoded));
    memcpy(broken, wire, wireSize); broken[4] = 9;
    assert(!decode(broken, wireSize, decoded));
    memcpy(broken, wire, wireSize); broken[5] = 9;
    assert(!decode(broken, wireSize, decoded));
    memcpy(broken, wire, wireSize); broken[8] = 0; broken[9] = 0;
    assert(!decode(broken, wireSize, decoded));
    memcpy(broken, wire, wireSize); broken[wireSize - 1] ^= 0x80;
    assert(!decode(broken, wireSize, decoded));
    assert(!decode(wire, wireSize - 1, decoded));

    Frame invalid;
    makeFrame(invalid, REQUEST, 1, 0, hi, sizeof(hi));
    assert(encode(invalid, broken, sizeof(broken)) == 0);
    makeFrame(invalid, EVENT, 1, 1, hi, sizeof(hi));
    assert(encode(invalid, broken, sizeof(broken)) == 0);
    makeFrame(invalid, REQUEST, 1, 1, hi, sizeof(hi));
    invalid.payloadLength = MAX_PAYLOAD + 1;
    assert(encode(invalid, broken, sizeof(broken)) == 0);

    // Stream parser handles every split point and preserves frame order.
    Frame response;
    const uint8_t status[] = {'o','k'};
    makeFrame(response, RESPONSE, 0x0002, 7, status, sizeof(status));
    uint8_t second[MAX_FRAME_SIZE] = {};
    const size_t secondSize = encode(response, second, sizeof(second));
    assert(secondSize > 0);
    for (size_t split = 0; split <= wireSize; ++split) {
        Parser parser;
        Frame out;
        bool found = false;
        for (size_t i = 0; i < split; ++i)
            found = parser.feed(wire[i], out) || found;
        for (size_t i = split; i < wireSize; ++i)
            found = parser.feed(wire[i], out) || found;
        assert(found);
        assert(out.command == 1 && out.payloadLength == 2);
        assert(parser.bufferedBytes() == 0);
    }

    Parser parser;
    Frame out[4];
    uint8_t stream[2 * MAX_FRAME_SIZE + 8];
    size_t pos = 0;
    stream[pos++] = 'n'; stream[pos++] = 'o'; stream[pos++] = 'i'; stream[pos++] = 's'; stream[pos++] = 'e';
    memcpy(stream + pos, wire, wireSize); pos += wireSize;
    stream[pos++] = 0xff; stream[pos++] = 0x00;
    memcpy(stream + pos, second, secondSize); pos += secondSize;
    size_t count = 0;
    Frame parsed;
    for (size_t i = 0; i < pos; ++i)
        if (parser.feed(stream[i], parsed)) out[count++] = parsed;
    assert(count == 2);
    assert(out[0].command == 1 && out[1].command == 2);
    assert(parser.bufferedBytes() == 0);

    // A corrupted frame must not prevent recovery at the next valid magic.
    memcpy(broken, wire, wireSize); broken[wireSize - 1] ^= 0x40;
    memcpy(stream, broken, wireSize);
    memcpy(stream + wireSize, second, secondSize);
    Parser recovery;
    size_t recovered = 0;
    for (size_t i = 0; i < wireSize + secondSize; ++i)
        if (recovery.feed(stream[i], parsed)) out[recovered++] = parsed;
    assert(recovered == 1 && out[0].command == 2);

    // Firmware command dispatcher is pure and can be verified without Arduino.
    using namespace HzUsbServiceCommands;
    Context context;
    context.panel = "35";
    context.version = "2.9.7";
    context.uptimeMs = 1234;
    context.freeHeap = 5678;
    Result result;
    Frame request;
    Frame reply;
    context.negotiated = true;
    const uint8_t badHello[] = {1, 0x00, 0x04};
    makeFrame(request, REQUEST, CMD_HELLO, 1, badHello, sizeof(badHello));
    assert(dispatch(request, reply, context, result));
    assert(responseStatus(reply) == STATUS_VERSION_MISMATCH);
    assert(!context.negotiated);

    makeFrame(request, REQUEST, CMD_IDENTIFY, 2, 0, 0);
    assert(dispatch(request, reply, context, result));
    assert(responseStatus(reply) == STATUS_INVALID_STATE);

    const uint8_t hello[] = {2, 0x00, 0x04};
    makeFrame(request, REQUEST, CMD_HELLO, 3, hello, sizeof(hello));
    assert(dispatch(request, reply, context, result));
    assert(responseStatus(reply) == STATUS_OK);
    assert(context.negotiated && reply.payloadLength == 5);
    assert(reply.payload[2] == 2 && reply.payload[3] == 0 && reply.payload[4] == 4);

    makeFrame(request, REQUEST, CMD_IDENTIFY, 4, 0, 0);
    assert(dispatch(request, reply, context, result));
    assert(responseStatus(reply) == STATUS_OK);
    char json[256] = {};
    memcpy(json, reply.payload + 2, reply.payloadLength - 2);
    assert(strstr(json, "\"panel\":\"35\"") != 0);
    assert(strstr(json, "\"version\":\"2.9.7\"") != 0);

    // HZDP v4 dossier, branding, navigation and palette transfer: ordered chunks,
    // safe exact retransmit, CRC and semantic validation before persistence.
    const uint8_t bundle[] = {
        'H','Z','D','P',4,1,1,3,5,3,1,'a','b','c',
        'T','i','t','l','e','S','u','b',
        0,12,7,4,'c','h','a','t','.','g','e','n','e','r','a','l',
        'G','e','n','e','r','a','l','c','h','a','t',
        7,4,'t','h','e','m','e','.','a','d','a','r','k',
        0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,0x22,
        7,9,
        7,5,6,1,'r','a','n','k','.','x','R',
        9,7,1,1,'g','r','o','u','p','.','x','G','T'
    };
    Context transferContext;
    transferContext.negotiated = true;
    Result transferResult;
    Frame transferRequest;
    Frame transferReply;
    uint8_t beginPayload[8];
    write32(beginPayload, sizeof(bundle));
    write32(beginPayload + 4, crc32(0, 0, bundle, sizeof(bundle)));
    makeFrame(transferRequest, REQUEST, CMD_SET_PROFILE_BEGIN, 20,
              beginPayload, sizeof(beginPayload));
    assert(dispatch(transferRequest, transferReply, transferContext, transferResult));
    assert(responseStatus(transferReply) == STATUS_OK);

    uint8_t chunkPayload[128];
    write32(chunkPayload, 0);
    memcpy(chunkPayload + 4, bundle, 12);
    makeFrame(transferRequest, REQUEST, CMD_SET_PROFILE_CHUNK, 21,
              chunkPayload, 16);
    assert(dispatch(transferRequest, transferReply, transferContext, transferResult));
    assert(responseStatus(transferReply) == STATUS_OK);

    // Replaying the exact same acknowledged chunk is idempotent.
    makeFrame(transferRequest, REQUEST, CMD_SET_PROFILE_CHUNK, 22,
              chunkPayload, 16);
    assert(dispatch(transferRequest, transferReply, transferContext, transferResult));
    assert(responseStatus(transferReply) == STATUS_OK);

    // Partial overlap/out-of-order chunks are rejected without advancing state.
    write32(chunkPayload, 11);
    chunkPayload[4] = bundle[11];
    makeFrame(transferRequest, REQUEST, CMD_SET_PROFILE_CHUNK, 23,
              chunkPayload, 5);
    assert(dispatch(transferRequest, transferReply, transferContext, transferResult));
    assert(responseStatus(transferReply) == STATUS_BAD_REQUEST);
    assert(transferContext.profileReceived == 12);

    makeFrame(transferRequest, REQUEST, CMD_SET_PROFILE_COMMIT, 24, 0, 0);
    assert(dispatch(transferRequest, transferReply, transferContext, transferResult));
    assert(responseStatus(transferReply) == STATUS_BAD_REQUEST);

    write32(chunkPayload, 12);
    memcpy(chunkPayload + 4, bundle + 12, sizeof(bundle) - 12);
    makeFrame(transferRequest, REQUEST, CMD_SET_PROFILE_CHUNK, 25,
              chunkPayload, static_cast<uint16_t>(4 + sizeof(bundle) - 12));
    assert(dispatch(transferRequest, transferReply, transferContext, transferResult));
    assert(responseStatus(transferReply) == STATUS_OK);
    makeFrame(transferRequest, REQUEST, CMD_SET_PROFILE_COMMIT, 26, 0, 0);
    assert(dispatch(transferRequest, transferReply, transferContext, transferResult));
    assert(responseStatus(transferReply) == STATUS_OK && transferResult.applyProfileBundle);
    finishProfileCommit(transferContext, true);
    assert(!transferContext.profileTransferActive);

    const uint8_t rights[] = {0, 1, 3, 15};
    makeFrame(request, REQUEST, CMD_SET_RANK_PERMISSIONS, 5, rights, sizeof(rights));
    assert(dispatch(request, reply, context, result));
    assert(responseStatus(reply) == STATUS_OK && result.writeRankPermissions);
    assert(result.rankPermissions[0] == 0 && result.rankPermissions[1] == 1);
    assert(result.rankPermissions[2] == 3 && result.rankPermissions[3] == 15);

    const uint8_t badRights[] = {0, 1, 16, 15};
    makeFrame(request, REQUEST, CMD_SET_RANK_PERMISSIONS, 6, badRights, sizeof(badRights));
    assert(dispatch(request, reply, context, result));
    assert(responseStatus(reply) == STATUS_BAD_REQUEST && !result.writeRankPermissions);

    makeFrame(request, REQUEST, CMD_ENTER_ROM_BOOT, 7, 0, 0);
    assert(dispatch(request, reply, context, result));
    assert(responseStatus(reply) == STATUS_OK && result.enterRomBoot);

    makeFrame(request, REQUEST, 0x7777, 8, 0, 0);
    assert(dispatch(request, reply, context, result));
    assert(responseStatus(reply) == STATUS_UNSUPPORTED);

    // Arbitrary noise cannot accumulate in the parser.
    uint8_t noise[4096] = {};
    Parser bounded;
    for (size_t i = 0; i < sizeof(noise); ++i)
        assert(!bounded.feed(noise[i], parsed));
    assert(bounded.bufferedBytes() <= 3);
}
"""

with tempfile.TemporaryDirectory(prefix="hzsc2-wire-") as directory:
    source = os.path.join(directory, "protocol.cpp")
    executable = os.path.join(directory, "protocol")
    with open(source, "w", encoding="utf-8") as handle:
        handle.write(SOURCE)
    subprocess.run(
        [COMPILER, "-std=c++11", "-Wall", "-Wextra", "-Werror",
         "-I", ROOT, source, "-o", executable],
        check=True,
    )
    subprocess.run([executable], check=True)

print("Firmware HZSC/2 frame protocol tests passed")
