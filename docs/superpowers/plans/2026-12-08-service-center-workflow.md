# Unified Service Center Workflow Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Deliver one coherent Service Center window for device preparation, profile editing, faithful preview, diagnostics and one-action profile/firmware installation.

**Architecture:** Retain the existing Tk application shell and shared `DeviceWorker`; consolidate the current Overview/Firmware/Profiles/Maps pages into one guided workflow without spawning editor windows. Profile Designer and Map Studio remain embedded workspaces. Firmware and profile deployment call typed device-service operations and present a concise preflight summary before the operator confirms.

**Tech Stack:** Python 3.10+, Tkinter/ttk, existing profile library, Map Studio/editor_data, pyserial, HZSC/2 transport, PyInstaller.

**Spec:** `docs/superpowers/specs/2026-12-08-service-center-workflow-design.md`

## Global Constraints

- One application window; no standalone profile-editor or map-editor windows.
- No separate "open map editor" action in the firmware workflow.
- Normal firmware installation must not expose internal ZIP/package selection.
- Device identity and package compatibility are shown before installation; explicit board selection is used only when handshake cannot identify the device.
- Preview geometry is independent editor state: 3.5 portrait/landscape, 5-inch and retained 7-inch preview.
- Profile preview uses the same profile descriptors, tokens and constraints as firmware; it must not become a separate source of truth.
- Do not redesign Map Studio's proven project formats or discard existing map workflows.

## Review Focus

- No device connected, multiple serial devices, stale COM port or a device disconnecting during a worker operation.
- Device reports a supported panel but an incompatible firmware/package; the UI must block installation and explain why.
- Device cannot complete HZSC handshake; the UI must not guess the board silently.
- Profile has missing/unknown optional fields or assets; preview remains stable and validation errors are actionable.
- Rapid navigation while a background operation is active must not create concurrent writes or stale completion dialogs.

---

### Task 1: Define the guided application state and navigation contract

**Files:**
- Modify: `tools/flasher/flasher_gui.py`
- Modify: `tools/service_center/device_service.py`
- Test: create `tools/tests/test_service_center_navigation.py` and extend `tools/flasher/gui_smoke.py`.

**Interfaces:**
- Application states: `DISCONNECTED`, `CONNECTING`, `READY`, `BUSY`, `ERROR`.
- Pages/workspaces: `DEVICE`, `PROFILE`, `MAPS`, `INSTALL`; navigation state must not create a second top-level window.
- Existing `DeviceWorker` event contract remains `log/stage/progress/done`.

- [ ] Step 1: Add `test_navigation_changes_embedded_page`, `test_busy_operation_blocks_conflicting_navigation`, `test_disconnect_returns_to_device_page`, `test_reconnect_refreshes_identity` and `test_only_one_tk_root_is_created` to `tools/tests/test_service_center_navigation.py`.
- [ ] Step 2: Run `python tools/tests/test_service_center_navigation.py`.
  Expected: FAIL until state is centralized.
- [ ] Step 3: Implement one application state controller and bind page enablement/availability to that state.
- [ ] Step 4: Run navigation tests and `python tools/flasher/gui_smoke.py`.
  Expected: PASS; one Tk root and no editor Toplevel is created.
- [ ] Step 5: Commit `refactor(service-center): centralize workflow state`.

### Task 2: Embed Profile Designer and Map Studio into the main shell

**Files:**
- Modify: `tools/flasher/flasher_gui.py`
- Modify: `tools/flasher/map_editor_app.py`
- Modify: `tools/flasher/map_editor.py`
- Modify: `tools/flasher/editor_data.py`
- Test: `tools/tests/test_map_editor_handlers.py`, `tools/tests/test_service_center_profiles.py`, `tools/tests/test_service_center_navigation.py`.

**Interfaces:**
- Profile editor receives and returns a validated profile object; no hidden second window owns mutable profile state.
- Map Studio opens/saves through the existing project APIs and shared worker/event lifecycle.
- All editor callbacks return to the same application shell and shared status/log area.

- [ ] Step 1: Add `test_profile_designer_stays_embedded`, `test_map_studio_stays_embedded`, `test_editor_switch_preserves_profile_state` and `test_editor_switch_preserves_map_project` to `tools/tests/test_service_center_navigation.py`.
- [ ] Step 2: Run `python tools/tests/test_service_center_navigation.py` and `python -m unittest tools.tests.test_map_editor_handlers tools.tests.test_service_center_profiles -v`.
  Expected: FAIL for any existing detached editor route.
- [ ] Step 3: Embed both workspaces in the existing page host; remove the firmware-page map-editor launch button and any detached editor entry points.
- [ ] Step 4: Run `python -m unittest tools.tests.test_map_editor_handlers tools.tests.test_service_center_profiles -v` and GUI smoke.
  Expected: PASS; map formats and current edit operations remain intact.
- [ ] Step 5: Commit `feat(service-center): embed profile and map workspaces`.

### Task 3: Make profile preview reflect firmware UI semantics

**Files:**
- Modify: `tools/service_center/horizon_profiles.py`
- Modify: `tools/flasher/flasher_gui.py`
- Modify/create: shared profile component descriptors and semantic style tokens under `tools/service_center/`.
- Modify: firmware UI/profile descriptor source only where needed to expose the same identifiers.
- Test: create `tools/tests/test_profile_preview_contract.py`; also run `tools/tests/test_service_center_profiles.py` and `tools/tests/test_display_dimensions_runtime.py`.

**Interfaces:**
- Preview input is a validated profile plus independent preview target/orientation.
- Renderer resolves section IDs, theme tokens, rank/group labels and supported widget descriptors from one shared contract.
- Hardware-only widgets are explicitly marked; preview does not claim to emulate radio/hardware behavior.

- [ ] Step 1: Add `test_hermes_preview_35_portrait`, `test_hermes_preview_35_landscape`, `test_hermes_preview_50`, `test_horizon_preview_35_portrait`, `test_horizon_preview_35_landscape`, `test_horizon_preview_50` and `test_7_inch_preview_does_not_enable_build_target` to `tools/tests/test_profile_preview_contract.py`.
- [ ] Step 2: Run `python tools/tests/test_profile_preview_contract.py`.
  Expected: FAIL for mismatched/undefined firmware descriptors and unsupported profile tokens.
- [ ] Step 3: Implement a shared descriptor/token layer and use it in the preview; do not hardcode a second set of menu labels, capability IDs or theme keys.
- [ ] Step 4: Run preview tests and compare screenshots/layout metrics against the corresponding firmware screen fixtures.
  Expected: section order, fixed OS settings slot, theme colors and layout dimensions match the target contract.
- [ ] Step 5: Commit `feat(service-center): render firmware-faithful profile preview`.

### Task 4: Replace package picking with device-aware installation summary

**Files:**
- Modify: `tools/flasher/flasher_gui.py`
- Modify: `tools/service_center/device_service.py`
- Modify: `tools/flasher/firmware_catalog.py`
- Modify: `tools/flasher/flasher.py`
- Test: `tools/tests/test_device_service_usb.py`, `tools/tests/test_build_auto_package.py`, and create `tools/tests/test_guided_install.py`.

**Interfaces:**
- `identify_device()` returns board/panel/build/protocol capabilities.
- `build_install_summary(device, selected_profile, catalog) -> InstallSummary`.
- `install_selected(device, summary, progress_callback) -> InstallResult`; package selection stays internal to catalog/compatibility logic.

- [ ] Step 1: Add `test_detected_35_selects_35_package`, `test_detected_50_selects_50_package`, `test_missing_compatible_package_blocks_install`, `test_ambiguous_device_requires_selection`, `test_profile_only_apply_does_not_flash` and `test_firmware_install_includes_selected_profile` to `tools/tests/test_guided_install.py`.
- [ ] Step 2: Run `python tools/tests/test_guided_install.py`.
  Expected: FAIL until the guided install controller exists.
- [ ] Step 3: Implement the install summary with device identity, current/new OS version, board, selected game profile and data-preservation note.
- [ ] Step 4: Replace manual package chooser in normal flow with one primary action `Установить прошивку`; expose advanced recovery only in a clearly separate service path.
- [ ] Step 5: Run focused tests and frozen GUI smoke.
  Expected: PASS; normal user never chooses an internal firmware ZIP.
- [ ] Step 6: Commit `feat(service-center): add one-action device installation flow`.

### Task 5: Integrate diagnostics and result verification

**Files:**
- Modify: `tools/flasher/flasher_gui.py`
- Modify: `tools/service_center/device_service.py`
- Test: `tools/tests/test_device_service_usb.py` and create `tools/tests/test_service_center_diagnostics.py`.

**Interfaces:**
- Device page displays identity, firmware/protocol, storage/partition summary, battery/radio diagnostics when available, and last operation result.
- A completion dialog is shown only after a positive device response and post-operation verification.

- [ ] Step 1: Add `test_diagnostics_are_read_only`, `test_unsupported_diagnostics_capability_is_visible`, `test_incomplete_result_is_not_success` and `test_reconnect_after_reboot_refreshes_status` to `tools/tests/test_service_center_diagnostics.py`.
- [ ] Step 2: Run `python tools/tests/test_service_center_diagnostics.py`.
  Expected: FAIL until diagnostics and post-operation verification are wired.
- [ ] Step 3: Connect diagnostics to HZSC/2 read-only commands; do not block UI while waiting for device responses.
- [ ] Step 4: Verify profile identity/version after profile apply and firmware identity after reboot; distinguish "written" from "booted and verified".
- [ ] Step 5: Run GUI smoke, all host tests and 3.5/5 firmware builds.
  Expected: PASS; errors are visible and no success is reported on timeout/disconnect.
- [ ] Step 6: Commit `feat(service-center): verify device operations and diagnostics`.
