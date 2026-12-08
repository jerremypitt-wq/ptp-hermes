# Horizon USB Service Protocol v2 — design proposal

**Status:** host framing codec and tests only. No firmware command handler has been migrated. The running firmware still implements HZSC/1 text commands (INFO, RIGHTS, BOOT); do not send HZSC/2 frames until both firmware and Service Center ship the v2 implementation together.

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
| Magic | 4 | ASCII `HZSC` |
| Version | 1 | `2` |
| Kind | 1 | REQUEST=1, RESPONSE=2, EVENT=3 |
| Command | 2 | Command ID |
| Sequence | 2 | Request correlation ID; zero reserved for unsolicited events |
| Payload length | 2 | Number of payload bytes, maximum 1024 |

The header is followed by the payload and a 4-byte CRC32. CRC32 is IEEE 802.3 / CRC-32/ISO-HDLC (reflected polynomial 0xEDB88320, init 0xFFFFFFFF, xorout 0xFFFFFFFF), matching Python `zlib.crc32`. It is calculated over the header bytes after Magic (Version through Payload Length) concatenated with the payload. The CRC field itself is excluded.

CRC32 detects accidental corruption; it is not authentication or encryption. USB physical access is the trust boundary. Destructive recovery still requires explicit operator confirmation and strict board/partition compatibility checks.

The host codec lives in `tools/service_center/protocol_v2.py`. It supports exact frame encode/decode and incremental stream parsing across arbitrary read boundaries, discards noise/corrupt frames, and retains only a bounded incomplete frame.

## Command map (proposed)

| ID | Command | Purpose |
|---:|---|---|
| 0x0001 | HELLO | Negotiate protocol version and capability bitmap |
| 0x0002 | IDENTIFY | Board ID, panel ID, chip, firmware/build version, protocol version |
| 0x0003 | GET_STATUS | Current operation, uptime, boot state |
| 0x0004 | GET_DIAGNOSTICS | Heap, storage use, battery/voltage if present, radio state |
| 0x0005 | GET_PARTITIONS | Read-only partition map and filesystem state |
| 0x0006 | GET_LOG_PAGE | Bounded, paginated diagnostic log retrieval |
| 0x0010 | SET_PROFILE_BEGIN | Start profile transaction with schema, size and SHA-256 |
| 0x0011 | SET_PROFILE_CHUNK | Transfer a bounded profile/asset chunk |
| 0x0012 | SET_PROFILE_COMMIT | Validate and atomically activate the complete profile |
| 0x0020 | OTA_BEGIN | Start update after board/version/partition preflight |
| 0x0021 | OTA_DATA | Transfer image chunks with offset/sequence validation |
| 0x0022 | OTA_FINISH | Verify image hash and schedule boot only when valid |
| 0x0030 | REBOOT | Normal reboot |
| 0x0031 | ENTER_ROM_BOOT | Acknowledge, close USB and enter ESP32-S3 ROM download mode |
| 0x0040 | RECOVERY_PREPARE | Read-only recovery preflight and explicit operation summary |
| 0x0041 | RECOVERY_ERASE | Explicitly authorized destructive erase; never implicit |
| 0x0042 | RECOVERY_WRITE | Write a validated recovery image |

Command IDs are reserved design values, not implemented firmware commands.

## Payload and response rules

- Small metadata payloads use UTF-8 JSON with a documented schema per command.
- Binary transfer commands use a compact binary payload with explicit offset and byte count; chunk payloads should stay below 768 bytes even though the frame maximum is 1024.
- Every RESPONSE repeats the request sequence and command ID. EVENT frames use sequence 0.
- Responses begin with a uint16 status code; success payload follows. Proposed status codes: OK, UNSUPPORTED, BAD_REQUEST, BAD_CRC, BUSY, INVALID_STATE, STORAGE_ERROR, FLASH_ERROR, BOARD_MISMATCH, VERSION_MISMATCH, AUTH_REQUIRED.
- Unknown commands return UNSUPPORTED; malformed frames do not trigger a device operation.
- Retry only idempotent read commands automatically. Write chunks must be offset- and sequence-aware so retries cannot duplicate or reorder data.
- Host timeouts are command-specific: short for identity/status, longer for logs and chunk writes. A timeout never implies that a destructive operation did not happen; query operation status before retry.

## Safety and transaction rules

1. IDENTIFY and GET_PARTITIONS are read-only and must precede any update.
2. Reject a package whose chip, board/panel ID, flash geometry, partition layout, version policy or hash does not match the device.
3. SET_PROFILE_BEGIN/CHUNK/COMMIT writes to a staging file, validates the full profile and assets, then atomically swaps the active profile. It must not reformat the filesystem or erase unrelated user data.
4. OTA is permitted only when the detected partition table supports a safe inactive-slot flow. Otherwise use the separately confirmed ROM recovery path.
5. Normal OTA/profile operations preserve NVS and LittleFS. Recovery erase is never part of ordinary update.
6. ENTER_ROM_BOOT sends and flushes its response before restart, matching the current HZSC/1 behavior.
7. Host and firmware must advertise compatible protocol versions and capabilities before any mutating command.

## Migration plan

- M0: agree and freeze this frame/command contract; host codec and parser tests (this branch).
- M1: implement the same bounded parser/encoder and command dispatcher in firmware with host simulator fixtures.
- M2: migrate INFO/RIGHTS/BOOT semantics to IDENTIFY/SET_PROFILE rights/ENTER_ROM_BOOT equivalents; remove HZSC/1 only when all deployed devices are reflashed.
- M3: implement GET_STATUS/DIAGNOSTICS/PARTITIONS/LOG with bounded responses and tests.
- M4: implement atomic profile transaction and update transaction, including hash and rollback tests.
- M5: implement explicit recovery preflight and destructive confirmation; validate on hardware.
- Do not claim diagnostics, full profile apply, OTA or safe recovery complete before corresponding firmware, host, CI and physical tests pass.
