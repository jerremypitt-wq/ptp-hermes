# Horizon USB Service Protocol v2

**Status (2026-12-08):** HZSC/2 frame codec/parser exists on host and firmware. The Service Center request client and the firmware command dispatcher are implemented for HELLO, IDENTIFY, GET_STATUS, SET_RANK_PERMISSIONS and ENTER_ROM_BOOT. Linux host regression and C++ protocol tests pass. Both target firmware builds and frozen Windows application tests are in progress. Physical USB validation has not yet been performed.

## Goals

- One versioned protocol for device identity, diagnostics, logs, profile application, updates and recovery.
- Bounded payloads and parser memory; safe under arbitrary USB read fragmentation and noise.
- Request/response correlation, explicit status codes and integrity checking.
- Separate control/diagnostic traffic from binary profile/firmware transfer.
- Never format NVS/LittleFS during ordinary profile or firmware updates.

## Frame format

All multi-byte integers are little-endian. The fixed header is 12 bytes:

| Field | Size | Meaning |
|---|---:|---|
| Magic | 4 | ASCII \`HZSC\` |
| Version | 1 | \`2\` |
| Kind | 1 | REQUEST=1, RESPONSE=2, EVENT=3 |
| Command | 2 | Command ID |
| Sequence | 2 | Request correlation ID; zero reserved for unsolicited events |
| Payload length | 2 | Number of payload bytes, maximum 1024 |

The header is followed by the payload and a 4-byte CRC32. CRC32 is IEEE 802.3 / CRC-32/ISO-HDLC (reflected polynomial 0xEDB88320, init 0xFFFFFFFF, xorout 0xFFFFFFFF), matching Python \`zlib.crc32\`. It is calculated over the header bytes after Magic (Version through Payload Length) concatenated with the payload. The CRC field itself is excluded.

CRC32 detects accidental corruption; it is not authentication or encryption. USB physical access is the trust boundary. Destructive recovery still requires explicit operator confirmation and strict board/partition compatibility checks.

The host codec lives in \`tools/service_center/protocol_v2.py\`. The firmware codec/parser lives in \`src/germes/HzUsbServiceProtocol.h\`; command validation and response construction are in \`src/germes/HzUsbServiceCommands.h\`. Both parsers are bounded and recover after noise/corrupt frames.

## Command map

| ID | Command | Status |
|---:|---|---|
| 0x0001 | HELLO | Implemented |
| 0x0002 | IDENTIFY | Implemented |
| 0x0003 | GET_STATUS | Implemented |
| 0x0004 | GET_DIAGNOSTICS | Reserved; not implemented |
| 0x0005 | GET_PARTITIONS | Reserved; not implemented |
| 0x0006 | GET_LOG_PAGE | Reserved; not implemented |
| 0x0010 | SET_PROFILE_BEGIN | Reserved; not implemented |
| 0x0011 | SET_PROFILE_CHUNK | Reserved; not implemented |
| 0x0012 | SET_PROFILE_COMMIT | Reserved; not implemented |
| 0x0013 | SET_RANK_PERMISSIONS | Transitional four-rank profile bridge |
| 0x0020 | OTA_BEGIN | Reserved; not implemented |
| 0x0021 | OTA_DATA | Reserved; not implemented |
| 0x0022 | OTA_FINISH | Reserved; not implemented |
| 0x0030 | REBOOT | Reserved; not implemented |
| 0x0031 | ENTER_ROM_BOOT | Implemented |

\`SET_RANK_PERMISSIONS\` is a temporary profile-level bridge for the current four built-in rank masks. Its four-byte payload contains one 0..15 permission mask per rank. It is not a per-player ACL or an organizer grant. Once the full profile transaction is implemented, these rights will travel as part of the profile bundle and this standalone command can be retired.

## Payload and response rules

- Every RESPONSE repeats the request sequence and command ID. EVENT frames use sequence 0.
- Every response payload begins with a little-endian uint16 status code; success data follows.
- Current status codes: OK=0, UNSUPPORTED=1, BAD_REQUEST=2, BUSY=3, INVALID_STATE=4, STORAGE_ERROR=5, FLASH_ERROR=6, BOARD_MISMATCH=7, VERSION_MISMATCH=8.
- HELLO request payload is \`<BH\`: requested protocol version and maximum payload. The response success data is the negotiated version and maximum payload in the same format.
- IDENTIFY success data is UTF-8 JSON with \`panel\`, \`version\`, \`chip\` and \`board\`.
- GET_STATUS success data is UTF-8 JSON with \`uptimeMs\` and \`freeHeap\`.
- SET_RANK_PERMISSIONS request payload is exactly four bytes; each value must be in 0..15.
- ENTER_ROM_BOOT has an empty request payload. The device sends and flushes the correlated success response before waiting 120 ms and entering ESP32-S3 ROM download mode.
- Unknown commands return UNSUPPORTED; malformed frames do not trigger a device operation.
- Host ignores stale responses with a mismatched sequence/command and uses command-specific deadlines. A timeout never implies that a destructive operation did not happen.

## Safety and transaction rules

1. HELLO negotiation must succeed before any non-HELLO command.
2. IDENTIFY and GET_PARTITIONS are read-only and must precede any update.
3. Reject a package whose chip, board/panel ID, flash geometry, partition layout, version policy or hash does not match the device.
4. SET_PROFILE_BEGIN/CHUNK/COMMIT must write to a staging file, validate the full profile and assets, then atomically swap the active profile. It must not reformat the filesystem or erase unrelated user data.
5. OTA is permitted only when the detected partition table supports a safe inactive-slot flow. Otherwise use the separately confirmed ROM recovery path.
6. Normal OTA/profile operations preserve NVS and LittleFS. Recovery erase is never part of ordinary update.
7. Host and firmware must advertise compatible protocol versions and capabilities before any mutating command.

## Migration and remaining work

- M0: freeze frame/CRC contract and host codec — implemented.
- M1: firmware codec/parser, command dispatcher and host request client — implemented; Linux host tests pass.
- M2: migrate INFO/RIGHTS/BOOT semantics to HZSC/2 — source cutover implemented; 3.5/5 firmware CI and frozen Windows CI are pending; physical USB validation remains.
- M3: implement GET_DIAGNOSTICS, GET_PARTITIONS and GET_LOG_PAGE with bounded responses and tests.
- M4: implement atomic profile transaction, including duplicate/out-of-order chunks, hash validation and rollback tests.
- M5: implement explicit recovery preflight and destructive confirmation; validate on hardware.
- Do not claim diagnostics, full profile apply, OTA or safe recovery complete before corresponding firmware, host, CI and physical tests pass.
