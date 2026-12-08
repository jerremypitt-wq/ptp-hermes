# USB Service Protocol Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the limited HZSC/1 text service with a bounded, versioned USB protocol that supports device identity, diagnostics and safe profile transfer.

**Architecture:** Reuse the host HZSC/2 codec proposed in PR #12, synchronize that branch with the current `horizon-os` base, and implement the matching parser/dispatcher in firmware. Keep USB service control traffic separate from ROM/esptool flashing transport. The host must negotiate protocol version and capabilities before any mutating command.

**Tech Stack:** C++11/Arduino ESP32-S3 USB Serial/JTAG, Python 3.10+, pyserial, zlib CRC32, existing PlatformIO environments and host test harnesses.

**Spec:** `docs/superpowers/specs/2026-12-08-usb-service-protocol-design.md`

## Global Constraints

- Active firmware targets are 3.5-inch and 5-inch; 7-inch remains deferred.
- Preserve Meshtastic PKI, radio routing and current storage contents.
- Never send HZSC/2 frames before successful protocol negotiation.
- Normal service operations must not erase NVS, LittleFS, bootloader or partition table.
- Keep bounded frame payloads, parser memory, serial timeouts and transfer chunk sizes.
- CRC detects accidental corruption; it is not authentication.
- ROM recovery remains a separate explicit recovery path.

## Review Focus

- Arbitrary USB read fragmentation, including a split magic prefix and split CRC.
- Noise, corrupt CRC, unsupported version, oversized payload and resynchronization without unbounded buffering.
- Device disconnect or timeout during a mutating transfer; host must query status or abort safely rather than assume failure means no write occurred.
- Duplicate/out-of-order chunks and repeated commit requests must not corrupt or activate partial data.
- Unknown command/capability must fail with an explicit status and never execute a partial operation.

---

### Task 1: Integrate the HZSC/2 host codec on the current base

**Files:**
- Create/merge: `tools/service_center/protocol_v2.py` from PR #12.
- Create/merge: `tools/tests/test_service_protocol_v2.py` from PR #12.
- Modify: `.github/workflows/*` protocol test invocation as required by the existing Windows CI.
- Reference: PR #12, `work/service-protocol-v2-design`.

**Interfaces:**
- Produces `Frame(kind: int, command: int, sequence: int, payload: bytes, version: int)`.
- Produces `encode_frame(kind, command, sequence, payload=b"") -> bytes`, `decode_frame(data, max_payload=1024) -> Frame`, and `FrameParser.feed(chunk) -> list[Frame]`.

- [ ] Step 1: Add a base-sync regression check proving the codec and test are present on the latest `horizon-os` without dropping changes made after PR #12's base.
- [ ] Step 2: Run `python tools/tests/test_service_protocol_v2.py`.
  Expected: existing framing, CRC, size-limit, fragmentation and resynchronization tests pass.
- [ ] Step 3: Resolve any conflict by preserving current branch changes and the exact documented HZSC/2 wire contract; do not silently alter the frame layout.
- [ ] Step 4: Run `python tools/tests/test_service_protocol_v2.py` and the Windows CI workflow.
  Expected: PASS; frozen EXE still imports and packages the codec without using it prematurely.
- [ ] Step 5: Commit `feat(service): integrate HZSC2 host framing`.

### Task 2: Implement the firmware frame parser and response encoder

**Files:**
- Modify: `src/germes/GermesUsbService.h`
- Modify: `src/germes/GermesUsbService.cpp`
- Create: a focused codec header under `src/germes/` if the parser can be tested independently.
- Test: create `tools/tests/test_usb_service_protocol.py`; include it in `tools/tests/run_native.py` if it is a native critical-path suite.

**Interfaces:**
- `GermesUsbService::begin(const char *firmwareVersion, const char *panelId)`.
- `GermesUsbService::poll()` remains the non-blocking entry point.
- Parser consumes arbitrary byte spans and emits validated frames; dispatcher receives only validated frames and returns a bounded response frame.

- [ ] Step 1: Add `test_frame_roundtrip`, `test_crc32_reference_vector`, `test_parser_fragmentation`, `test_parser_concatenated_frames`, `test_parser_noise_resynchronization`, `test_parser_rejects_bad_crc`, `test_parser_rejects_invalid_kind_version` and `test_parser_rejects_oversized_payload` in `tools/tests/test_usb_service_protocol.py`.
- [ ] Step 2: Run `python tools/tests/test_usb_service_protocol.py`.
  Expected: FAIL because the firmware codec/parser does not yet exist.
- [ ] Step 3: Implement the C++ codec with the same constants and CRC coverage as `protocol_v2.py`; keep a fixed-size receive buffer and no heap allocation per byte.
- [ ] Step 4: Run `python tools/tests/test_usb_service_protocol.py`.
  Expected: PASS with no compiler warnings under the test's `-Wall -Wextra -Werror` flags.
- [ ] Step 5: Add a firmware build check for `elecrow-adv-35-germes` and `elecrow-adv-50-germes`.
  Expected: both compile; no HZSC/2 command is sent by the host yet.
- [ ] Step 6: Commit `feat(firmware): add bounded HZSC2 USB framing`.

### Task 3: Add protocol negotiation, identification and read-only service commands

**Files:**
- Modify: `src/germes/GermesUsbService.cpp`
- Modify: `tools/service_center/device_service.py`
- Test: `tools/tests/test_device_service_usb.py` and firmware native service dispatcher tests.

**Interfaces:**
- Command IDs follow the accepted PR #12 contract: HELLO, IDENTIFY, GET_STATUS, GET_DIAGNOSTICS, GET_PARTITIONS and GET_LOG_PAGE.
- Host exposes `negotiate_service(port, timeout) -> DeviceInfo` and `get_device_status(port, timeout) -> DeviceStatus`; use typed validated results rather than raw untrusted JSON dictionaries.

- [ ] Step 1: Add `test_negotiate_service_success`, `test_negotiate_rejects_unsupported_version`, `test_negotiate_rejects_missing_capability`, `test_negotiate_rejects_malformed_response`, `test_request_rejects_wrong_sequence_or_command`, `test_request_times_out` and `test_request_handles_disconnect` to `tools/tests/test_device_service_usb.py`.
- [ ] Step 2: Run `python -m unittest tools.tests.test_device_service_usb -v`.
  Expected: FAIL for the new HZSC/2 behavior while existing HZSC/1 tests remain unchanged until the cutover task.
- [ ] Step 3: Implement HELLO and IDENTIFY on firmware; return board/panel identity, chip, firmware version, protocol version and capability bitmap.
- [ ] Step 4: Implement bounded status, diagnostics, partition readout and paginated log responses. Partition query is read-only and must not invoke esptool or mutate flash.
- [ ] Step 5: Implement host request correlation, command-specific deadlines and typed decoding.
- [ ] Step 6: Run `python -m unittest tools.tests.test_device_service_usb -v` and both firmware builds.
  Expected: PASS; unknown commands return UNSUPPORTED; malformed frames trigger no operation.
- [ ] Step 7: Commit `feat(service): negotiate and inspect Horizon devices`.

### Task 4: Add transactional profile transfer

**Files:**
- Modify: `src/germes/GermesUsbService.cpp`
- Modify: `src/germes/GermesConfig.cpp` or the profile storage module introduced by the profile-runtime plan.
- Modify: `tools/service_center/device_service.py`
- Test: service-protocol native tests and `tools/tests/test_device_service_usb.py`.

**Interfaces:**
- Host operation: `apply_profile(port, bundle, timeout, progress_callback=None) -> ApplyResult`.
- Device commands: SET_PROFILE_BEGIN, SET_PROFILE_CHUNK and SET_PROFILE_COMMIT from PR #12.
- Transfer metadata contains schema version, byte length, SHA-256 and profile ID; chunks contain explicit offset and byte count.

- [ ] Step 1: Create `tools/tests/test_service_profile_transfer.py` with `test_complete_transfer_commits`, `test_duplicate_chunk_is_idempotent`, `test_missing_chunk_prevents_commit`, `test_out_of_order_chunk_is_rejected`, `test_bad_hash_prevents_commit`, `test_invalid_profile_prevents_commit`, `test_storage_full_preserves_active_profile`, `test_disconnect_before_commit_preserves_active_profile` and `test_retry_after_commit_reports_existing_result`.
- [ ] Step 2: Run `python tools/tests/test_service_profile_transfer.py` and `python tools/tests/test_usb_service_protocol.py`.
  Expected: FAIL for unimplemented transaction states.
- [ ] Step 3: Implement staging-file writes with strict size/offset bounds, full-bundle validation and SHA-256 verification.
- [ ] Step 4: Activate only after complete validation using the filesystem's safe replacement semantics; retain the previous profile until commit succeeds.
- [ ] Step 5: Add failure-injection tests proving the active profile and unrelated files remain unchanged after every pre-commit failure.
- [ ] Step 6: Run `python tools/tests/run_all.py`, `python tools/tests/test_service_profile_transfer.py`, `python tools/tests/test_usb_service_protocol.py` and 3.5/5 builds.
  Expected: PASS; no erase or format call appears in the profile path.
- [ ] Step 7: Commit `feat(service): apply profiles transactionally over USB`.

### Task 5: Cut over host and firmware together

**Files:**
- Modify: `tools/service_center/device_service.py`
- Modify: `src/germes/GermesUsbService.cpp`
- Modify: `tools/tests/test_device_service_usb.py`
- Modify: `tools/service_center/README.md`

**Interfaces:**
- HZSC/2 is the only supported production service protocol after the coordinated reflashing release.
- `probe_device_info` and `apply_rank_permissions` HZSC/1-specific calls are replaced by negotiated identify/profile operations; rank rights travel as part of the complete profile bundle, not a separate RIGHTS command.

- [ ] Step 1: Add tests that reject old/malformed HZSC/1 service traffic and prevent a host from sending mutation commands before HELLO succeeds.
- [ ] Step 2: Run `python -m unittest tools.tests.test_device_service_usb -v`, `python tools/tests/test_usb_service_protocol.py` and the firmware native test.
  Expected: FAIL until the cutover is implemented.
- [ ] Step 3: Remove the HZSC/1-only INFO/RIGHTS/BOOT flow after HZSC/2 host and firmware are both available in the same release candidate.
- [ ] Step 4: Verify ROM download transition acknowledges and flushes before reboot; keep esptool reset policy separate.
- [ ] Step 5: Run all host tests, both target builds, Windows CI and physical USB tests on 3.5/5.
  Expected: host and device negotiate the same protocol; ROM recovery remains available; normal profile apply preserves user data.
- [ ] Step 6: Commit `feat(service): complete HZSC2 service cutover`.

