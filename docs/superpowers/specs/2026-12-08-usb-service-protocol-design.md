# USB Service Protocol — subsystem design

**Status:** Approved scope; initial HZSC/2 transport and service cutover implemented in the current branch. Firmware build, frozen Windows packaging and physical USB validation remain pending.  
**Parent:** `2026-12-08-horizon-parallel-program-design.md`.

## Intent

Give Horizon Service Center one deterministic USB control plane for identifying a running PDA, reading diagnostics and safely applying a profile. Firmware and host must use the same versioned contract.

## Approaches considered

- Keep HZSC/1 text commands and add more ad-hoc lines: fastest locally, but no robust framing, correlation or bounded binary transfer.
- Replace USB service with direct ROM/esptool only: useful for recovery and firmware writing, but cannot inspect a running OS or apply a profile without reboot.
- Adopt HZSC/2 framed service commands while keeping ROM transport separate: selected because PR #12 already contains a host framing proposal and it supports both live servicing and existing recovery.

## Design

- Adopt the 12-byte HZSC/2 header and CRC32 contract from PR #12 without silently changing field order or checksum coverage.
- Use bounded payloads (maximum 1024 bytes), explicit kind/command/sequence, request-response correlation, and events with sequence zero.
- Host and firmware negotiate version/capabilities before sending any mutating command.
- Every response begins with a uint16 little-endian status code. HELLO exchanges protocol version and maximum payload; IDENTIFY and GET_STATUS return bounded UTF-8 JSON.
- Implemented initial commands: HELLO (0x0001), IDENTIFY (0x0002), GET_STATUS (0x0003), SET_RANK_PERMISSIONS (0x0013, temporary four-rank profile bridge), ENTER_ROM_BOOT (0x0031).
- Reserved follow-up commands: GET_DIAGNOSTICS, GET_PARTITIONS, GET_LOG_PAGE and SET_PROFILE_BEGIN/CHUNK/COMMIT.
- The profile transaction remains staged, size/hash/schema validated and committed atomically. Duplicate/out-of-order chunks and reconnects are explicit future states.
- Keep ROM/esptool as a separate path for firmware flashing and recovery. Do not claim OTA rollback safe until the partition table and boot behavior prove it.
- HZSC/1 is removed only in a coordinated firmware + host release because all deployed panels can be reflashed.

## Constraints and non-goals

No NVS/LittleFS erase during normal profile or firmware update. CRC is not authentication. No radio stack changes. No runtime network access. No automatic retry of non-idempotent destructive operations. SET_RANK_PERMISSIONS is profile-level, not a per-player permission grant, and will be absorbed into the full profile transaction.

## Acceptance

Host and firmware parse the same frames, reject malformed/oversized input, recover from stream noise, identify both supported panels, provide read-only diagnostics and transfer a profile without losing the previous active profile on failure.
