# USB Service Protocol Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the limited HZSC/1 text service with a bounded, versioned USB protocol that supports device identity, diagnostics and safe profile transfer.

**Architecture:** Integrate the PR #12 host frame contract, implement matching bounded C++ codec/parser and a pure command dispatcher, then use one HZSC/2 client for device identity, rank-rights bridge and ROM transition. Keep USB service control traffic separate from ROM/esptool flashing transport. Full profile transaction and diagnostics remain follow-up tasks.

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

- [x] Step 1: Integrate the host codec from PR #12 on top of the approved Service Center plan branch.
- [x] Step 2: Add host framing, CRC, fragmentation, noise recovery and malformed-frame tests.
- [x] Step 3: Add `ServiceClient` with request correlation, stale-response rejection, negotiation and command deadlines.
- [x] Step 4: Windows CI test stage passed on 2026-12-08; frozen EXE packaging/smoke is still running.
- [ ] Step 5: Commit/merge the completed HZSC/2 host framing slice after full Windows workflow succeeds.

### Task 2: Implement the firmware frame parser and response encoder

**Files:**
- Modify: `src/germes/GermesUsbService.h`
- Modify: `src/germes/GermesUsbService.cpp`
- Create: `src/germes/HzUsbServiceProtocol.h` and `src/germes/HzUsbServiceCommands.h`.
- Test: `tools/tests/test_usb_service_protocol_wire.py` compiles the codec and dispatcher with `-Wall -Wextra -Werror`.

**Interfaces:**
- `GermesUsbService::begin(const char *firmwareVersion, const char *panelId)`.
- `GermesUsbService::poll()` remains the non-blocking entry point.
- Parser consumes arbitrary byte spans and emits validated frames; dispatcher receives only validated frames and returns a bounded response frame.

- [x] Step 1: Add a C++ golden CRC vector, frame round-trip, invalid-field, fragmentation, concatenation, noise-resync and bounded-buffer test in `tools/tests/test_usb_service_protocol_wire.py`.
- [x] Step 2: Confirm RED in CI while `HzUsbServiceProtocol.h` was absent.
- [x] Step 3: Implement allocation-free C++ codec/parser and `HzUsbServiceCommands.h` dispatcher.
- [x] Step 4: Linux host regression suite passed with `-Wall -Wextra -Werror` on 2026-12-08.
- [ ] Step 5: Complete firmware builds for `elecrow-adv-35-germes` and `elecrow-adv-50-germes`.
- [ ] Step 6: Commit/merge the completed firmware framing slice after both builds pass.

### Task 3: Add protocol negotiation, identification and read-only service commands

**Files:**
- Modify: `src/germes/GermesUsbService.cpp`
- Modify: `tools/service_center/device_service.py`
- Test: `tools/tests/test_device_service_usb.py` and firmware native service dispatcher tests.

**Interfaces:**
- Command IDs follow the accepted PR #12 contract: HELLO, IDENTIFY, GET_STATUS, GET_DIAGNOSTICS, GET_PARTITIONS and GET_LOG_PAGE.
- Host exposes `negotiate_service(port, timeout) -> DeviceInfo` and `get_device_status(port, timeout) -> DeviceStatus`; use typed validated results rather than raw untrusted JSON dictionaries.

- [x] Step 1: Add host fake-serial tests for negotiation, identity, stale sequence, device error status, unsupported panel, rank masks and timeout.
- [x] Step 2: Migrate host USB service operations to the HZSC/2 `ServiceClient`; Windows test stage passed on 2026-12-08.
- [x] Step 3: Implement firmware HELLO, IDENTIFY and GET_STATUS; identity includes panel, firmware version, chip and board.
- [ ] Step 4: Implement GET_DIAGNOSTICS, GET_PARTITIONS and GET_LOG_PAGE; these remain unsupported.
- [x] Step 5: Implement request correlation, stale-response rejection, negotiation and bounded command deadlines. Typed dataclasses remain a cleanup item.
- [ ] Step 6: Complete both firmware builds and the frozen Windows workflow.
- [ ] Step 7: Commit/merge after CI and physical USB validation.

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

- [ ] Step 1: Add explicit rejection tests for legacy HZSC/1 text commands and mutation before HELLO.
- [ ] Step 2: Run host protocol tests, both firmware builds, Windows CI and physical USB tests.
- [x] Step 3: Remove HZSC/1 INFO/RIGHTS/BOOT text handling from the current host and firmware source; all operations now use HZSC/2 frames.
- [x] Step 4: ROM transition sends and flushes the correlated HZSC/2 acknowledgement before the 120 ms restart; esptool remains separate.
- [ ] Step 5: Verify host/device negotiation on both physical 3.5/5 panels and complete profile apply without data loss.
- [ ] Step 6: Commit/merge the complete HZSC/2 service cutover after CI and hardware acceptance.

