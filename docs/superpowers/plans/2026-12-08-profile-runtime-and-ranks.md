# Profile Runtime and Game Ranks Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make portable game profiles operational on the PDA, including rank catalogs, per-rank permissions and rank selection in each participant's dossier.

**Architecture:** Keep the existing `.hprofile` schema as the source of game configuration and build a bounded firmware runtime that loads, validates and applies profile values independently of the board target. Preserve stable rank/group IDs and the existing Dossier2 radio envelope. The player selects their rank in the existing dossier editor; the selected rank maps to the permissions configured for that rank in the active profile.

**Tech Stack:** C++11/Arduino, LittleFS, existing checked-file/storage helpers, Python profile tooling, JSON Schema v1, Meshtastic PacketAPI.

**Spec:** `docs/superpowers/specs/2026-12-08-horizon-parallel-program-design.md`

## Global Constraints

- No organizer signatures, grants, expiry/revocation system, per-player permission issuance or new authorization layer.
- Rank catalog and rank-permission mapping are profile-level configuration; rank selection is part of the participant's dossier.
- Preserve the four built-in rank meanings and current rank-permission behavior; preserve custom rank entries already supported by `.hprofile`.
- Stable IDs, not labels or array positions, are canonical profile/network keys. Labels remain editable presentation.
- Preserve Meshtastic PKI, packet routing and Dossier2; do not introduce a new radio protocol for rights.
- Keep group count at the existing maximum of 15. Do not erase or format NVS/LittleFS or clear dossier/contact/chat/map data during profile apply.

## Review Focus

- Profile contains a rank option but no matching permission preset; behavior must be deterministic and documented, not accidentally inherit a privileged mask.
- A rank label is renamed or localized; its stable ID and permission mapping must remain unchanged.
- A participant changes rank in the dossier; the new value must be saved and announced using the existing Dossier2 identity mapping.
- A peer announces an unknown but syntactically valid rank ID; it must remain neutral/unknown rather than becoming the lowest rank or a privileged rank.
- Profile load or apply is interrupted; the previously active profile and user dossier must remain usable.

---

### Task 1: Normalize the profile rank/permission contract

**Files:**
- Modify: `profiles/schema/horizon-profile.schema.json`
- Modify: `profiles/builtin/hermes.json`
- Modify: `profiles/builtin/horizon.json`
- Modify: `tools/service_center/horizon_profiles.py`
- Test: `tools/tests/test_service_center_profiles.py`

**Interfaces:**
- Existing profile APIs remain: `add_dossier_option`, `rename_dossier_option`, `remove_dossier_option`, `update_access_profile`, `validate_profile`.
- `dossier.rankOptions[].id` is the canonical rank key; `accessProfiles[].legacyRankIndex` is migration-only and must be replaced or explicitly bridged to a stable `rankId` before deployment.
- Permission IDs remain `chat.announcements.send`, `map.poi.publish.global`, `map.poi.edit.any`, `map.poi.delete.any`.

- [ ] Step 1: Add tests for renamed rank labels, stable IDs, custom rank permissions, missing permissions, duplicate permission IDs, unknown permission IDs and removal of a rank referenced by the default dossier or an access preset.
- [ ] Step 2: Run `python -m unittest tools.tests.test_service_center_profiles -v`.
  Expected: new cases fail where the current legacy-index mapping is ambiguous or incomplete.
- [ ] Step 3: Update the schema and profile validator so each rank permission preset refers to a stable `rankId`; keep a controlled migration reader for current built-in profiles and user-created v1 profiles.
- [ ] Step 4: Update built-in Hermes/Horizon profiles to preserve their existing four-rank behavior and permission thresholds; do not invent extra rights.
- [ ] Step 5: Run `python -m unittest tools.tests.test_service_center_profiles -v`.
  Expected: PASS; round-trip export/import preserves rank IDs and rights exactly.
- [ ] Step 6: Commit `feat(profile): bind rank permissions to stable rank IDs`.

### Task 2: Implement firmware profile runtime and safe loading

**Files:**
- Create: `src/germes/GermesProfileRuntime.h`
- Create: `src/germes/GermesProfileRuntime.cpp`
- Modify: `src/germes/GermesConfig.h`
- Modify: `src/germes/GermesConfig.cpp`
- Test: new native runtime harness under `tools/tests/`; update `tools/tests/test_firmware_profile.py` where composition assertions apply.

**Interfaces:**
- `GermesProfileRuntime::loadActive(ProfileLoadResult &out)`
- `GermesProfileRuntime::validate(const uint8_t *data, size_t length, ProfileValidationResult &out)`
- `GermesProfileRuntime::permissionForRank(const char *rankId, uint8_t permission) -> bool`
- Runtime results distinguish absent/first-boot, valid, unsupported schema and corrupt/truncated profile; corruption must not silently overwrite the previous profile with defaults.

- [ ] Step 1: Add native tests for valid profile load, unsupported schema, truncated JSON, invalid IDs, unknown permissions, size limits and corrupt active profile with valid backup.
- [ ] Step 2: Run the new native test.
  Expected: FAIL because the profile runtime does not exist.
- [ ] Step 3: Implement bounded parsing and validation using the existing profile schema contract; avoid allocating unbounded nested structures.
- [ ] Step 4: Implement active-profile staging and last-known-good recovery; do not format the filesystem or overwrite user dossier data.
- [ ] Step 5: Run the new native test and `python tools/tests/test_firmware_profile.py`.
  Expected: PASS; corrupt profile is reported and previous valid profile remains active.
- [ ] Step 6: Commit `feat(firmware): load validated portable game profiles`.

### Task 3: Apply rank permissions consistently in firmware actions

**Files:**
- Modify: `src/germes/GermesConfig.h`
- Modify: `src/germes/GermesConfig.cpp`
- Modify: `src/germes/GermesChatUI.cpp`
- Modify: `src/germes/GermesMapUI.cpp`
- Modify: `src/germes/HzDossierProfileMap.h`
- Test: native permission harness and `tools/tests/test_dossier_identity_wire.py`.

**Interfaces:**
- `GermesConfig::hasRankPermission(rankIndex, permission)` remains the common local capability query, backed by the active profile's rank-ID mapping.
- Add a stable-ID lookup for `rankId → local profile index/permission mask`; unknown IDs return an explicit unknown result and never map to rank zero.
- UI handlers call the same permission query for visibility and final action validation.

- [ ] Step 1: Add regression tests proving announcements send, global map publish, edit-any and delete-any follow the configured rank masks, including a custom rank and renamed label.
- [ ] Step 2: Run the native permission test.
  Expected: FAIL for the current hard-coded announcement threshold and fixed four-entry runtime mapping.
- [ ] Step 3: Route all relevant action checks through the common capability query; preserve own-object ownership rules and the current behavior of sharing directly with a contact.
- [ ] Step 4: Verify that both the UI affordance and the final submit/delete handler enforce the same local permission.
- [ ] Step 5: Run native permission tests and `python tools/tests/test_dossier_identity_wire.py`.
  Expected: PASS; unknown rank IDs are neutral, known rank IDs map by stable key.
- [ ] Step 6: Commit `feat(firmware): enforce profile rank capabilities consistently`.

### Task 4: Drive the dossier rank selector and Dossier2 beacon from the active profile

**Files:**
- Modify: `src/germes/GermesSetupUI.cpp`
- Modify: `src/germes/GermesView.cpp`
- Modify: `src/germes/HzDossierProfileMap.h`
- Modify: `tools/tests/test_dossier_identity_wire.py`
- Modify: `docs/PROFILE_ROLE_IDENTITIES.md`

**Interfaces:**
- Dossier editor rank options are sourced from the active profile's rank catalog.
- Selecting a rank persists its stable `rankId`; the existing Dossier2 beacon transmits that ID.
- No grant, signature, public-key trust list or per-player ACL is created.

- [ ] Step 1: Add tests for selecting every built-in rank, a custom rank, renaming a rank, reboot/reload and sending/receiving an unknown rank key.
- [ ] Step 2: Run `python tools/tests/test_dossier_identity_wire.py`.
  Expected: FAIL for custom rank round-trip and runtime profile lookup until implemented.
- [ ] Step 3: Replace hard-coded rank dropdown options with active-profile options while preserving the existing dossier editor and Master-PIN gate.
- [ ] Step 4: Save the stable rank ID, derive the local display label and permission mask from the profile, and retain neutral display for unknown IDs.
- [ ] Step 5: Run `python tools/tests/test_dossier_identity_wire.py`, profile tests and both firmware builds.
  Expected: PASS; a rank chosen in the dossier is persisted and announced without changing Meshtastic transport.
- [ ] Step 6: Commit `feat(dossier): select profile ranks on device`.

### Task 5: End-to-end profile application and data-preservation verification

**Files:**
- Integrate with: HZSC/2 profile-transfer API from `2026-12-08-usb-service-protocol.md`.
- Modify: `tools/tests/test_service_center_profiles.py`
- Add: firmware/native storage transaction tests.

**Interfaces:**
- Service Center submits a validated `.hprofile` bundle through `apply_profile(port, bundle, timeout, progress_callback=None)`.
- Firmware validates and activates the profile independently of the firmware build/board target.

- [ ] Step 1: Add end-to-end simulator tests for valid apply, invalid profile, unsupported schema, storage full, disconnect before commit and rollback.
- [ ] Step 2: Run the new simulator tests.
  Expected: FAIL before the transfer/runtime integration.
- [ ] Step 3: Integrate the profile transfer with the runtime staging/validation/commit functions; preserve dossier values unless the user explicitly chooses to replace them.
- [ ] Step 4: Run `python tools/tests/run_all.py`, native storage tests and `build.bat --panel 35` / `build.bat --panel 50`.
  Expected: PASS; profile application does not invoke flash erase, NVS reset or LittleFS format.
- [ ] Step 5: Commit `feat(profile): deploy game profiles without reflashing`.
