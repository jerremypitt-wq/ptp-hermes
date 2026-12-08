# Offline Service Center Release and Acceptance Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Produce a reproducible one-file Horizon Service Center EXE containing every runtime dependency and supported firmware package for 3.5-inch and 5-inch devices, then prove it operates without network access.

**Architecture:** Continue the existing GitHub Actions Offline Release workflow, validated firmware catalog and PyInstaller one-file build. Strengthen artifact manifest checks and frozen application tests, then run a separate clean Windows offline acceptance procedure that exercises the actual EXE and a physical PDA.

**Tech Stack:** GitHub Actions Windows runner, Python, PyInstaller, esptool, pyserial, Tkinter, ZIP/SHA-256 manifest tooling, ESP32-S3 ROM flashing.

**Spec:** `docs/superpowers/specs/2026-12-08-offline-release-acceptance-design.md`

## Global Constraints

- EXE must include the supported 3.5-inch and 5-inch firmware ZIPs, Python runtime, esptool, serial libraries, GUI and resources.
- Runtime must not download packages, libraries, drivers, profiles or assets from the internet.
- 7-inch firmware is excluded from the supported release matrix.
- Firmware catalog must reject missing, duplicate, malformed, wrong-panel or hash-mismatched packages.
- Normal update must preserve NVS and LittleFS; erase/recovery is separate and explicit.
- CI-only artifacts are not described as hardware-tested or clean-PC verified.

## Review Focus

- Missing or empty firmware catalog in a frozen EXE.
- EXE launched from a path containing spaces or non-ASCII characters.
- Missing hidden PyInstaller resource or native dependency.
- Network disabled with no cached Python/package files.
- Wrong panel, malformed manifest, altered ZIP or partition mismatch before any flash write.

---

### Task 1: Make release inputs deterministic

**Files:**
- Modify: `.github/workflows/horizon-os-offline-release.yml`
- Modify: `tools/flasher/build_service_center_release.py`
- Modify: `tools/flasher/build_firmware_catalog.py`
- Modify: `tools/flasher/firmware_catalog.py`
- Test: create `tools/tests/test_offline_release_bundle.py`; also run `tools/tests/test_build_auto_package.py`.

**Interfaces:**
- Release manifest enumerates exact panel ID, firmware version, package filename, byte size and SHA-256.
- Catalog loader returns only validated embedded package records.

- [ ] Step 1: Add `test_empty_catalog_is_rejected`, `test_duplicate_panel_is_rejected`, `test_wrong_panel_is_rejected`, `test_modified_zip_hash_is_rejected`, `test_missing_manifest_is_rejected` and `test_size_or_hash_mismatch_is_rejected` to `tools/tests/test_offline_release_bundle.py`. Also add a workflow guard that prints and validates the `click` version for the GitHub Actions Python, the PlatformIO CLI interpreter and `$HOME/.platformio/penv` before and after the firmware/package commands.
- [ ] Step 2: Run `python tools/tests/test_offline_release_bundle.py` and `python -m unittest tools.tests.test_build_auto_package -v`.
  Expected: FAIL for any missing validation branch.
- [ ] Step 3: Diagnose which Python environment runs each PlatformIO/package command; pin `click>=8.0.4,<8.4` in that exact environment (not only a neighboring venv), run `pip check` in every participating interpreter, then implement fail-closed catalog construction and release input verification.
- [ ] Step 4: Run focused tests.
  Expected: PASS; all PlatformIO environments report `click<8.4`, `pip check` succeeds in each, and invalid release inputs fail before EXE packaging.
- [ ] Step 5: Commit `fix(release): validate all embedded firmware inputs`.

### Task 2: Verify frozen dependency closure

**Files:**
- Modify: `tools/flasher/build_exe.bat`
- Modify: PyInstaller spec/hidden-import configuration used by `tools/flasher/build_service_center_release.py`.
- Modify: `tools/flasher/gui_smoke.py`
- Test: `tools/tests/test_build_bat_windows.py` and frozen GUI/CLI smoke workflow.

**Interfaces:**
- Release output: `HorizonServiceCenter.exe` plus optional CLI companion; the GUI EXE is the field operator deliverable.
- Frozen app resolves resources from its own bundle and never falls back to a source checkout or network.

- [ ] Step 1: Add frozen smoke checks for firmware catalog presence, package hashes, profile built-ins, map resources, serial library and esptool entry point to `tools/flasher/gui_smoke.py`.
- [ ] Step 2: Run `python tools/flasher/gui_smoke.py` on Windows after building the EXE.
  Expected: FAIL if any dependency/resource is missing from the one-file bundle.
- [ ] Step 3: Update packaging/hidden imports and resource inclusion based on the exact missing-resource report.
- [ ] Step 4: Run `tools/flasher/build_exe.bat` and the full Windows CI workflow.
  Expected: PASS; EXE starts in an isolated temporary directory with no source tree.
- [ ] Step 5: Commit `test(release): verify frozen offline dependency closure`.

### Task 3: Add clean-machine offline acceptance procedure

**Files:**
- Create: `docs/OFFLINE_WINDOWS_ACCEPTANCE.md`
- Modify: `tools/flasher/README-BUYER.txt`
- Test: manual clean Windows VM checklist; automate every deterministic check that can run in CI.

**Interfaces:**
- Acceptance record captures Windows version, EXE SHA-256, firmware package versions/hashes, network-disabled state, device panel/serial VID, result and logs with secrets redacted.

- [ ] Step 1: Document a clean Windows VM setup with networking disabled before the first EXE launch; no Python, Git, VS Code or PlatformIO preinstalled.
- [ ] Step 2: Run the procedure against the produced EXE.
  Expected: app opens, finds embedded firmware and profiles, detects supported USB device, displays a summary and performs the selected operation without network requests.
- [ ] Step 3: Record failures with exact logs and update the package only for reproducible missing dependencies.
- [ ] Step 4: Repeat on both 3.5-inch and 5-inch panels.
  Expected: correct package is selected automatically; no cross-panel image is offered.
- [ ] Step 5: Commit `docs(release): define clean Windows offline acceptance`.

### Task 4: Verify data preservation and physical flash workflow

**Files:**
- Modify: `tools/flasher/flasher.py`
- Modify: `tools/flasher/partition_table.py`
- Modify: `tools/flasher/README.md`
- Test: `tools/tests/test_offline_release_bundle.py` and physical hardware acceptance log.

**Interfaces:**
- Preflight compares chip, board/panel, flash geometry and critical partition contract before any write.
- Normal update writes only the intended application/boot selection fields and never invokes full-chip erase or filesystem format.

- [ ] Step 1: Add `test_wrong_chip_is_rejected`, `test_wrong_panel_is_rejected`, `test_partition_offset_mismatch_is_rejected`, `test_partition_size_mismatch_is_rejected`, `test_missing_required_partition_is_rejected` and `test_malformed_flash_manifest_is_rejected` to `tools/tests/test_offline_release_bundle.py`.
- [ ] Step 2: Run `python tools/tests/test_offline_release_bundle.py`.
  Expected: FAIL until each mismatch is rejected before flash write.
- [ ] Step 3: Implement fail-closed preflight and preserve the existing explicit destructive recovery path.
- [ ] Step 4: On test devices only, back up NVS/LittleFS and user files, flash 3.5/5 with the normal path, reboot, verify profile/data and restore test data if required.
- [ ] Step 5: Run full host suite, both firmware builds, Windows CI and Offline Release workflow.
  Expected: PASS for automation; physical acceptance separately recorded for each panel. Do not call a CI-only artifact hardware-tested.
- [ ] Step 6: Commit `test(release): verify safe offline PDA servicing`.
