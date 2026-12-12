# Horizon OS + Horizon Service Center — roadmap

**Status (2026-12-08):** profile-storage backend and Profile Designer (including local access-preset editing) are implemented; Map Studio compatibility audit and integrated editor stages M1–M4 are complete. Stage 2 profile-runtime work is not complete; Service Center desktop work remains in progress. Firmware/service protocol deployment is not ready.  
**Canonical development repository:** `jerremypitt-wq/ptp-hermes`  
**Active integration branch:** `horizon-os`

## Goal

Maintain one Horizon OS codebase with two built-in, editable and exportable configuration profiles:

- **Hermes** — current Hermes labels, names, and profile-specific enumerations.
- **Horizon** — current Horizon labels, names, and profile-specific enumerations.

Core behavior, screens, radio stack, storage, diagnostics, and update mechanism are shared. Profiles contain configuration and presentation, not separate firmware logic. Profiles can be exported/imported and are not tied to a panel diagonal.

Horizon Service Center is a multi-function configuration and maintenance application: profile designer, map editor, network initial-setup editor, diagnostics and firmware flashing.

## Repository inventory — initial findings

- Both repositories use the same pinned `device-ui` revision and Meshtastic-derived source tree.
- Both have their own `platformio.ini`, build scripts, firmware packaging, flasher, and CI workflows.
- Hermes has profile-specific sources under `src/horizon/`; Horizon has corresponding sources under `src/horizon/`.
- Both contain a 3.5-inch CrowPanel Advance target, but their build definitions use different board names/macros and are not yet a unified build contract.
- Hermes already documents 3.5/5/7-inch profiles; Horizon currently documents the 3.5-inch target as its supported standalone environment. Build and packaging paths also differ.
- Existing flashers are repository-specific. They should be consolidated into the Service Tool rather than maintained as two product-specific applications.
- This is an initial tree/configuration inspection, not yet a line-by-line behavioral equivalence audit. No application source has been merged or removed in this stage.

## Architecture decisions

1. **One source of truth:** Hermes repository becomes the integration home for the combined firmware and Service Tool. Preserve Horizon's identity as a build/runtime profile, not as a second source tree.
2. **Profile boundary:** expose a small product-profile interface for names, section labels, menu captions, enumerations, branding, and profile defaults. Do not fork shared logic behind profile macros.
3. **Board boundary:** describe each hardware revision/diagonal in a board manifest (display/touch, radio pin map, memory, filesystem/partition contract, supported features). Profile selection and board selection are independent.
4. **Build identity:** every binary embeds OS version, selected board/build target ID, semantic firmware version, build commit, and service-protocol version. The applied user profile is runtime configuration and must not restrict the build target.
5. **Compatibility:** Horizon OS builds use a common service/update protocol. The same portable profile can be applied to any supported diagonal; board/diagonal selection is separate at build/flash time. Normal update preserves NVS and LittleFS.
6. **Updater safety:** use application OTA into the inactive slot when the existing firmware and partition table support it. Keep the ROM/esptool path as recovery, with explicit board selection if firmware cannot identify the hardware.
7. **No silent downgrade or cross-board flash:** validate board ID, chip family, image size, protocol compatibility, and package hash before writing.

## Stages and acceptance criteria

### Stage 1 — Inventory and migration baseline
- Compare both source trees, build configuration, CI, packaging, partition tables, and flashers.
- Categorize files as common, profile-specific, board-specific, or obsolete.
- Produce a migration map and identify behavioral differences that require decisions.
- **Exit:** reviewable report and baseline tests; no functionality removed.

### Stage 2 — Unified firmware profiles
- Add shared profile descriptor and select Hermes/Horizon at build time.
- Move only genuinely profile-specific strings/enums/branding into profile data.
- Consolidate duplicate implementations and retain the same UI and runtime behavior.
- **Exit:** both profiles build from the same source tree and pass common tests.

### Stage 3 — Unified board/build/package matrix
- One canonical board manifest and build command.
- Generate Hermes/Horizon artifacts from the same validated build pipeline.
- Embed metadata and produce signed/hashed manifests (hash verification first; signing key management separately).
- **Exit:** deterministic, labeled packages; CI builds supported target combinations.

### Stage 4 — Device service protocol
- Versioned framed USB protocol with bounded payloads, sequence numbers, CRC, timeouts, and explicit error responses.
- Initial commands: HELLO/IDENTIFY, GET_DIAGNOSTICS, GET_PARTITIONS, GET_LOG, REBOOT, PREPARE_UPDATE, OTA_BEGIN/DATA/FINISH, SET_PROFILE where supported.
- Keep diagnostic/log traffic separate from binary transfer frames.
- **Exit:** protocol tests and host simulator; both profiles implement the same contract.

### Stage 5 — Horizon Service Center MVP
- Windows desktop app first, packaged as a standalone executable.
- Automatic port discovery and reconnect after reboot/USB re-enumeration.
- Device identity, installed OS/profile, board/display, firmware version, radio/storage/voltage diagnostics.
- Select firmware release/build target independently from the applied configuration profile; compatibility preflight; progress and recoverable error handling.
- **Exit:** can identify a running supported device and perform a safe profile update without manual esptool commands.

### Stage 6 — Recovery and expanded board support
- ROM recovery wizard and bootloader entry support, with clear instructions when hardware straps require physical intervention.
- Expand board profiles only after hardware manifests and builds are verified.
- **Exit:** tested recovery path and explicit board identity in packages.

### Stage 7 — Release and maintenance
- Shared release notes, artifact naming, CI, versioning, regression matrix, and documented rollback.
- **Exit:** user can update, switch profile, diagnose, and recover using one Service Tool.

## Safety gates

- Never erase NVS/LittleFS during an ordinary firmware/profile update.
- Never overwrite bootloader or partition table during OTA.
- Do not infer the physical display size from a generic USB identifier.
- Do not report a hardware test as passed unless it was performed on the actual board.
- Keep the existing known-good firmware artifacts available until the unified builds have been field-tested.

## Confirmed product decisions

1. **Built-in profile library:** create Hermes and Horizon as the two initial built-in profiles. Each is editable, clonable and exportable; custom profiles can be imported/exported.
2. **Profile portability:** a profile is not linked to 3.5/5/7-inch diagonal or board target. Select the target independently during build/flash; the same profile can be installed on any supported diagonal.
3. **Preview modes:** Profile Designer offers 3.5-inch portrait, 3.5-inch landscape, 5-inch and 7-inch previews. These modes only show how the configuration will look and do not alter profile portability.
4. **Network profile scope:** initial setup values only — region, hop count, transmit/airtime, node type and channel configuration. Channels remain editable on the device. Do not include hardware restrictions or hardware-limit settings.
5. **Fixed OS section:** OS Settings remains a reserved section and cannot be renamed or removed.
6. **Preservation:** profile application must not format NVS/LittleFS or silently destroy device-side user changes.


## Development log

### 2026-12-07 — Checkpoint 1: profile storage and map-tool audit

**Completed**
- Added the first Service Center profile-storage backend under `tools/service_center/`: built-in profile discovery, validation of core invariants, custom profile save/list/delete, `.hprofile` import/export, asset SHA-256 checks and bounded ZIP/path handling.
- Added host tests for built-in profiles, fixed OS Settings section, portable profile constraints, package round-trip, hash mismatch, archive path traversal and custom profile lifecycle.
- Windows Service Center packaging/regression workflow passed on commit `f653cdf6c0477adfbb77589153ee8e1618878269`.
- Radio-boundary host/sanitizer workflow passed on the same commit.
- Added [Map Studio migration audit](MAP_STUDIO_MIGRATION_AUDIT.md). Confirmed that the two multi-map `.hzmap` format-2 archives are structurally incompatible despite sharing the same numeric version. The migration plan preserves Hermes stable point IDs and imports Horizon-only georeference anchors as desktop-only metadata.

**In progress / pending verification**
- Firmware build workflow run `47874627931` was still compiling Panel 35 and Panel 50 when this checkpoint was recorded. Do not treat either build as passed until the workflow reports success.
- Horizon multi-map import, canonical anchor storage, georeference UI integration and Service Center Map Studio shell integration have not yet been implemented.
- No physical PDA upload or hardware test is claimed.

**Next**
1. Implement canonical map project format v3 with a format-aware importer for legacy single-map, Horizon multi-map v2 and Hermes multi-map v2 archives.
2. Add fixture-driven tests proving point IDs, map IDs, previews and WGS84 anchors survive import/save/reopen.
3. Port the georeference workflow into the current Hermes editor without replacing its data model.
4. Continue profile designer and Service Center shell work after the map data boundary is stable.


### 2026-12-07 — Map migration implementation started

- Canonical map archive moved to format 3, with optional per-tab WGS84 anchors.
- Legacy Horizon multi-map format 2 is imported using its distinct `map<ID>.jpg` archive layout and manifest shape. Old Hermes multi-map format 2 and original single-map archives remain readable.
- Added deterministic point-ID assignment for Horizon imports because that legacy format did not store stable point IDs; reserved tab IDs below Horizon's `next_id` to prevent accidental reuse.
- Added host fixtures for Horizon import/anchor round-trip and Hermes v2 stable-ID preservation.
- **Verification pending:** no success claim until the Windows host workflow for the latest commit completes.


**Verification update — 2026-12-07:** The host regression test step passed on the map migration commit. This includes the new Horizon archive migration tests. Windows executable packaging and the full simulated radio/map job are still running; the 3.5/5 firmware matrix remains pending and is not inferred from host tests.


### 2026-12-07 — Map Studio georeference UI started

- Ported Horizon's WGS84 anchor editing workflow into the current Hermes editor, preserving the Hermes map-set model, stable point IDs, map tabs and preview controls.
- Added real Tk smoke coverage for anchor creation, project save/reopen and exclusion from PDA deployment output.
- **Status:** implementation committed; Windows GUI smoke and packaging checks pending.


### 2026-12-07 — Service Center single-app checkpoint

**Map migration:** M2 and M3 completed. Legacy Horizon v2, Hermes v2 and single-map archives load into canonical v3; WGS84 anchors persist in desktop projects only. Real Tk smoke tests cover anchor editing, save/reopen and exclusion from PDA data packages.

**Service Center integration:** M4 is in progress. Map Studio is now launched from the Service Center in the same process, uses the shared COM/baud selection and main log/progress queue, and is no longer a separate packaged GUI. The official GUI artifact is `HorizonServiceCenter.exe`; `HorizonServiceCenter-CLI.exe` is an optional console recovery tool. Firmware and map writes are mutually exclusive. Remaining M4 work: consolidate their worker/transport logic behind one shared device service and rerun the latest frozen package after the final close/log fixes.

**Verification**
- Windows host tests, real Tk UI, frozen GUI self-test and packaging passed on [run 47880309478](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/47880309478).
- Unsaved Map Studio exit guard passed host/Tk tests on commit `12676b63d8ae4614d2ff85316567b1852652c366`.
- Panel 35 and Panel 50 firmware build/package jobs passed on [run 47874627931](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/47874627931); 7-inch target was not built.
- No physical PDA flash, map upload or storage-preservation test is claimed.


### 2026-12-07 — Shared device worker implementation

- Introduced `tools/service_center/device_service.py` as the common worker foundation.
- Firmware flashing and map deployment now share one background-thread base, stdout/stderr-to-GUI queue bridge, exception logging, completion event format and exclusive-worker lifecycle.
- The main app uses one worker slot and one COM/baud selection. The Map Studio child window cannot start a second operation while firmware/map writing is active.
- Host regression tests, real Tk tests, PyInstaller builds, frozen GUI self-test and CLI smoke test passed on [run 47882023475](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/47882023475).
- Remaining: unify port resolution and the actual transport adapters into a single service API. This is not yet a full serial-service abstraction.
- The 3.5/5 firmware matrix is rebuilding on the same commit in [run 47882012295](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/47882012295); 7-inch remains deferred.


### 2026-12-07 — Shared device-operation infrastructure

Completed in this slice:
- Common DeviceWorker lifecycle, stdout/stderr capture, queue event protocol and exception reporting.
- Common serial-port resolver for firmware flashing and Map Studio.
- VID preservation from GUI port selection through both direct map upload and packaged map-data update, retaining the ESP32-S3 USB Serial/JTAG reset-mode hint.

Still in progress:
- Move the operation-specific firmware and map transport calls behind one higher-level DeviceService API. The current workers still delegate to the legacy operation modules.
- Latest completed Windows run 47883288678 passed host/Tk tests and frozen GUI/CLI packaging at commit e3d066b891a73d18cae7c20b9755c453fd227c31. Follow-up validation for VID propagation is running in 47883584610.
- Panel 35 and Panel 50 firmware builds were previously verified on run 47874627931; no firmware-source change was made in this Service Center slice. Panel 70 remains excluded.


### 2026-12-07 — Validation update

- Windows run 47883584610 completed successfully: VID propagation regression, host/Tk tests, frozen GUI build and CLI smoke all passed at commit 5431b8184d9edd54cee6af010b621a0370ec3f47.
- Final GUI branding and map-project dialog cleanup is being checked on run 47884173161 at commit 79c4668c0147354fedf7e14fba11417a8a9c2f98.
- Firmware matrix run 47883941770 was cancelled before Panel 35/50 compilation completed. The last successful Panel 35/50 build remains 47874627931. A fresh non-cancelled matrix is still required; Panel 70 remains excluded.
- No physical PDA flashing, map upload or storage-preservation test is claimed.


### 2026-12-07 — Shared device service regression tests and firmware matrix

- Added host regression coverage for QueueWriter, DeviceWorker success/failure paths, restoration of process stdout/stderr before completion, and serial-port resolver VID handling.
- Host regression job passed on firmware workflow run 47884572336 at commit edb2bf7cd6c880cca925947ddea5a5b9afcdcb4e.
- Panel 35 and Panel 50 build/package jobs are now running on that same commit. Both passed target-selection/authentication preflight; actual firmware and LittleFS compilation is still in progress.
- The 7-inch target remains intentionally excluded. CI results do not replace physical-device testing.


### 2026-12-07 — Service Center visual shell, first implementation slice

- Replaced the legacy Matrix-green / monospaced flasher skin with a graphite + teal desktop theme, Segoe UI typography, calmer controls and card-based surfaces.
- Rebuilt the main window around a persistent navigation rail, page header/status, Overview dashboard and dedicated Firmware workspace.
- Overview shows USB port discovery state and package/operation summary. Firmware workspace groups package selection, connection, safety options and operation log into separate cards.
- Map Studio remains launched from the same application process and retains the shared port, worker and log/progress pipeline.
- Added real-Tk smoke assertions for navigation between Overview and Firmware. Windows Tk/frozen packaging validation is running in [run 47886996917](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/47886996917); do not treat it as passed until completed.
- Profile Designer and Diagnostics are intentionally shown as unavailable navigation entries for now; no unfinished screen is presented as implemented functionality.
- This is a desktop-shell modernization only. It does not change firmware transport, profile storage, device protocol or PDA firmware.
- Panel 35/50 firmware matrix run [47884572336](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/47884572336) is still separate and pending at the time of this note.


### 2026-12-07 — Profile Designer first usable UI slice

- Added an enabled «Профили» workspace to the desktop Service Center navigation.
- Built-in Hermes and Horizon profiles load as in-memory copies; editing does not write to the source JSON files.
- The editor supports profile title/branding, menu section labels, adding/removing/reordering editable sections, theme and variant selection, and accent-color changes.
- A live generic PDA menu preview shows the fixed «Настройки» item at its reserved position. The fixed OS section is not selectable or editable from the menu editor.
- «Сохранить профиль…» writes a validated custom JSON profile to the user Documents profile folder using the existing atomic save backend. «Экспорт .hprofile» creates a portable package.
- The preview is deliberately diagonal-independent. This UI slice does not apply profiles to connected devices and does not change NVS/LittleFS.
- Diagnostics remains disabled and is not represented as implemented.
- Added real-Tk smoke coverage for opening the Profile Designer, adding/removing a custom section, and verifying the fixed OS section remains unchanged. Windows CI is triggered by these changes; record the final run after completion.
- Remaining Profile Designer work: import UX, logo/asset editing, richer permission/access-profile editor, and explicit profile deployment through the future service protocol.


#### Profile Designer validation checkpoint — 2026-12-07

- The Windows CI real-Tk test step passed on commit `c8206b4d761611ec895e2feb7fa7c2eb9c2eb074`, including Profile Designer page construction, built-in profile load, menu section add/remove, and fixed OS Settings invariant.
- The one-file Windows packaging and frozen-app smoke steps are still running in [workflow 47890086564](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/47890086564). Do not treat the distributable build as validated until that workflow completes.

### 2026-12-07 — Profile Designer: dossier defaults and frozen-app diagnostics

- Added editable starter-dossier defaults to the Profile Designer: callsign, character name, rank and group. Rank/group selectors are populated from each profile's own enumerations; the editor does not replace Hermes/Horizon labels with shared hard-coded lists.
- Saving a profile now persists the selected dossier defaults. The profile backend rejects callsign/character-name values longer than the firmware-compatible 39-character limit and rejects rank/group IDs that do not exist in the profile's option lists.
- Extended the real-Tk/frozen GUI smoke test to load, edit and serialize all four dossier defaults. Added host regression tests for unknown rank/group IDs and the 39-character limit.
- Investigated Windows workflow 47890086564: the real-Tk test and one-file EXE builds passed, but the frozen GUI self-test stalled until the 120-second timeout. This is a genuine packaging/runtime failure, not a passing build.
- Added a 35-second faulthandler watchdog to the frozen self-test and changed the Windows workflow to attach the captured stack trace when the executable stalls. The diagnostic rerun is pending; do not mark the frozen app as validated until it completes successfully.
- Access-profile/permission editing remains intentionally deferred: the profile's legacy permission arrays are not a trustworthy organizer authorization grant. The organizer-signed rights protocol must be implemented and enforced before the UI can present these as secure permissions.

### 2026-12-07 — Frozen profile resources, .hprofile import/export, validation hardening

- Root cause of Windows frozen-GUI failure in run `47894217903`: the stack trace ended in `App._profile_refresh_sources()` while loading built-in profiles. The PyInstaller command did not bundle the repository `profiles/` directory, so the one-file executable could not find `profiles/builtin/{hermes,horizon}.json` and opened a modal error dialog. This was not a Tk rendering deadlock.
- Updated `build_exe.bat` to include `profiles/` as PyInstaller data and updated `builtin_profiles()` to resolve resources from `sys._MEIPASS` in frozen mode while retaining the source-tree path in development mode.
- Frozen GUI `--self-test` now converts startup error dialogs into immediate test failures instead of allowing an unattended CI process to hang on a modal window.
- Added GUI import of `.hprofile` packages. Imported profiles are installed as editable custom JSON profiles; bundled assets are kept under the profile-specific asset directory and are included again on export. The GUI smoke test now imports a package containing a binary asset, checks the installed bytes, exports it again, and verifies a second import round-trip.
- Hardened package extraction: validates all archive entries and declared asset hashes before writing, caps archive file count and expanded size, stages extraction beside the destination, refuses to overwrite an existing destination, and atomically renames the completed staging directory into place.
- Hardened profile validation for rank/group IDs, labels, tags, legacy indices, access-profile references, permission identifiers, theme palettes/default variants, and asset paths/hashes. Legacy permission arrays remain metadata only; they are not represented as cryptographically authenticated game rights.
- Windows workflow path filters now include `profiles/**`, `tools/service_center/**`, and profile regression tests so changes to the backend cannot bypass Windows validation.
- Verification status: the earlier run `47894217903` failed for the missing packaged profile resources. All changes in this checkpoint are committed, but the new Windows frozen-app rerun and firmware host regression are pending. Do not mark the Windows executable as validated until the new run passes its frozen GUI and CLI checks. The prior 3.5-inch and 5-inch firmware matrix run `47894204068` passed, but predates this checkpoint.

### 2026-12-07 — Profile import safety and schema-invariant coverage

- Expanded validation to enforce the reserved OS Settings menu slot, bounded menu count, boot metadata, radio channel indices/roles/key modes, unique rank/group IDs/labels/tags/legacy indices, valid access-profile-to-rank references, permission identifier syntax, theme palette colors/default variants, and declared asset metadata.
- Profile imports reject case-insensitive duplicate asset paths and Windows-reserved/control-character path segments, as well as overlong paths. JSON nesting is bounded and recursion failures become ProfileError rather than crashing the GUI.
- Added host regression coverage for malformed nested types, reserved menu positions, radio channels, duplicate rank/group metadata, invalid permissions, theme variants/palettes, unsafe/case-colliding asset paths, frozen resource lookup, existing destination protection, and deep nesting.
- GUI smoke now uses an isolated temporary custom-profile directory; it imports a package containing a binary asset, checks the installed bytes, exports it again, and verifies a second import round-trip. This avoids polluting the developer's Documents folder or making the test depend on previous runs.
- Updated Service Center README with the actual implemented scope and explicit non-goals: no device profile deployment, no NVS/LittleFS formatting, no claim of signed game rights, and no claim that arbitrary logo assets are already rendered by firmware.
- CI note: the last completed Windows frozen-GUI run (`47894217903`) exposed the missing bundled profile directory. The correction and expanded tests are committed; the subsequent Actions runs have remained queued/startup-failed without creating runner jobs. The latest source revision therefore still requires a successful Windows rerun before the EXE can be called verified. The last successful firmware matrix (`47894204068`) built 3.5″ and 5″ before this profile-only checkpoint.

### 2026-12-07 — Final package-size and filesystem safety pass

- Added hard bounds for theme variant counts, dossier option/access-profile counts, permission counts, profile JSON size, expanded package size and archive entry count.
- `.hprofile` export now builds into a temporary sibling file and atomically replaces the destination only after ZIP close and fsync. It refuses to overwrite a source asset if the selected export path points at that asset.
- ZIP import now converts encrypted/unsupported/truncated archive errors into a normal profile validation error instead of leaking low-level exceptions to the GUI.
- Added regression tests for export/source collision and profile JSON size limits, in addition to the prior path, traversal, hash, and atomic-destination tests.
- The current branch head contains all code and documentation changes. GitHub Actions has not produced a runner job for the latest Windows/firmware checks yet; several earlier runs remain queued or report startup_failure. No green result is claimed for this checkpoint. The last verified 3.5″/5″ matrix remains run `47894204068` at its earlier commit.


### 2026-12-07 — Profile Designer: rank/group reference editor

- Added dedicated editor window for profile dossier rank and group enumerations. It supports add, rename and delete without modifying the built-in profile source; changes remain in the current editable profile model until the user saves.
- New options receive a unique profile-local ID and the next unused legacy index. Existing IDs and legacy indices are immutable during rename and are never compacted or renumbered.
- Deletion is blocked when an option is selected as the default dossier rank/group. Rank deletion is also blocked while an access-profile record refers to its legacy index. The editor displays this limitation rather than silently changing access mappings.
- Group short tags can be edited; duplicate labels/tags and invalid lengths are rejected by the profile backend.
- Added backend operations with regression tests for stable indices, duplicate validation, default references and access-profile references. UI selection refreshes the starter-dossier selectors after changes.
- Access-profile authorization remains metadata only. This editor does not grant network authority and does not replace the planned organizer-signed rights protocol.
- **Verification:** source changes are committed; Windows host/Tk/frozen GUI checks and Panel 35/50 build matrix must complete on the resulting commit before this checkpoint is marked CI-green. No hardware testing is claimed.


### 2026-12-07 — Stable dossier identity and fifteen-group cap

- The portable profile's immutable option `id` is designated as the canonical internal key; labels and short tags are presentation-only. `legacyIndex` is explicitly local compatibility metadata and is not a network identity.
- Built-in rank keys `rank.0`..`rank.3` are shared across Hermes/Horizon to map the four tier equivalents (Horizon Новичок ↔ Hermes Рядовой, etc.). Built-in group keys are namespaced because the same legacy index has different faction meanings in the two catalogs.
- Profile validator and JSON Schema now cap group lists at 15. The Service Center editor refuses a 16th group; generated group keys are profile-scoped and remain unchanged when labels are renamed. Existing default and permission references are protected.
- Added regression coverage for exactly 15 groups, refusal of group 16, profile key isolation and shared rank key equivalence.
- New contract: `docs/PROFILE_ROLE_IDENTITIES.md`. Runtime packet migration is not yet activated: current firmware still emits legacy numeric dossier beacons. The key-based versioned beacon, canonical-key storage and unknown-key fallback must land together before mixed-profile operation can be claimed complete.
- Offline one-file release requirements are captured in `docs/OFFLINE_SERVICE_CENTER_RELEASE.md`. Current CI artifacts are panel-specific flash ZIPs and the one-file EXE still uses an external ZIP picker; firmware packages are not yet embedded in the EXE. The "download one EXE and flash offline" release milestone remains open.


### 2026-12-08 — Profile access editor checkpoint

- Added a Service Center editor for the per-rank access presets already stored in
  portable profiles. It edits stable rank-to-access mappings and the audited
  local capabilities: announcement sending, global POI publishing, and
  deleting another participant's POI.
- Existing custom permission IDs are preserved when the three known toggles
  are edited. New rank entries receive an access preset without renumbering
  existing rank IDs or legacy indexes.
- The UI explicitly distinguishes local profile configuration from organizer-
  authenticated network authorization. Ownership checks for editing/deleting
  one's own POIs remain separate from global capabilities.
- Host regression tests cover existing and newly added ranks, stable access
  IDs, permission updates, and invalid input. Windows Tk/EXE validation and
  the 3.5″/5.0″ firmware CI matrix are pending for this checkpoint.
- Profile application to a device and signed organizer grants remain unimplemented.
- Dossier wire protocol is single-format: `GM:DOSSIER2` stable rank/group IDs on broadcast and direct text. Numeric `GM:DOSSIER` is dropped, not displayed as chat. Devices move together by reflashing; no dual-beacon or capability negotiation is planned. The legacy on-device dossier directory format is retired in favor of v3 stable-key records.


### 2026-12-08 — Preview geometry regression correction

- The 7-inch landscape option was already exposed in the Profile Designer, but the renderer still routed it through the 3.5-inch portrait fallback. Corrected its logical framebuffer geometry to 1024×600 and selected the wide chat workspace for both 5-inch and 7-inch landscape previews.
- Expanded the real-Tk smoke test to exercise all four screen form factors and assert that the 7-inch chat preview contains the chat and message-entry regions.
- This is a desktop preview correction only. It does not enable or build the deferred 7-inch firmware target, and it is not evidence of physical panel validation.
- Windows CI rerun is required before this correction is considered verified.


### 2026-12-08 — Profile Designer editors consolidated into one workspace

- Removed the remaining detached Tk top-level window for rank/group dictionary editing. The «Справочники» editor is now a fifth tab inside the existing Profile Designer notebook; the existing action selects that tab instead of creating another window.
- Rank and group editing retains stable IDs, rename/delete protections, and live refresh of starter-dossier selectors and preview. The editor is built once and reused, avoiding duplicate widget trees on repeated navigation.
- Updated the real-Tk smoke test to assert the editor is hosted by the main Profile Designer notebook and that no dossier editor top-level window is created.
- Windows CI validation is pending. This change addresses the last explicit detached editor window found in the Service Center GUI source; physical device behavior is unchanged.


### 2026-12-08 — Preview smoke assertion refinement

- The first real-Tk rerun reached the new 7-inch assertion but exposed an incorrect test assumption: the test was still on the Rights notebook tab, so it must not assert the Themes preview mode. The test now independently checks the selected chat screen and its rendered chat/input content without assuming a different editor tab.
- The 7-inch geometry and chat selection are implemented; validation remains pending on the latest Windows workflow.

- Follow-up hardening: the embedded rank/group lists now refresh when the selected profile changes, so the persistent editor cannot retain stale entries from the previously selected profile.


### 2026-12-08 — UI integration smoke alignment

- Updated the outer real-Tk smoke assertion to expect the fifth embedded «Справочники» tab introduced in the Profile Designer. This was the exact remaining failure in Windows CI after the 7-inch preview assertion was corrected.
- The UI branch is isolated as `work/ui-preview-and-tests`; no firmware or hardware target changes are included.


### 2026-12-08 — 7-inch preview aligned to firmware framebuffer

- Cross-checked `HorizonChatUI.cpp` and `HorizonBoard::ui()` geometry: both 5-inch and 7-inch landscape panels use an 800×480 logical framebuffer. Corrected the earlier desktop-only 1024×600 assumption; 7-inch preview now uses the firmware's actual 800×480 layout and tablet split-chat behavior.
- Strengthened the Tk smoke test to explicitly select the Themes/live-screen preview before asserting the 7-inch chat and input widgets. This prevents a false failure from testing the dossier inspector preview instead of the device screen.
- This is grounded in firmware source geometry, not a physical 7-inch board test. 7-inch firmware build/hardware validation remains deferred.

- Chat input placeholder now matches the firmware string exactly (`Сообщение...`), rather than using a typographic ellipsis in the desktop preview.


### 2026-12-08 — Preview typography and tile geometry matched to LVGL metrics

- Compared the desktop renderer against HorizonBoard::uiFor(), HorizonUI::buildMenu(), HorizonUI::addStatusBar(), HorizonUI::addNavHeader() and HorizonTheme font helpers.
- Matched the exact compact landscape vs portrait icon/label vertical offsets; the old preview incorrectly used portrait offsets for the 3.5-inch landscape layout.
- Matched logical font sizes to the firmware's fontSmall/fontNormal/fontMedium tiers: status strip, menu title, tile labels, footer, chat title/subtitle and message input. The home title is now left-aligned at the board's configured padding, as in LVGL.
- This improves visual correspondence without changing firmware UI or board behavior. The real-Tk smoke and static geometry checks are rerun in CI.


### 2026-12-08 — Firmware target decoupled from profile preview

- Found a product-architecture bug: the firmware catalog target was inferred from the Profile Designer preview diagonal. Selecting the 7-inch preview could silently select the 3.5-inch firmware, and changing the preview also re-ran firmware selection.
- Added a separate firmware target selector (3.5-inch SPI / 5.0-inch RGB) on the firmware page. A successful device handshake overrides and locks this selector to the detected panel; without a handshake, the user explicitly chooses the target for first installation.
- Profile preview changes now affect only the preview renderer and never the firmware package. 7-inch remains a preview-only mode and is not offered as a firmware target.
- Added real-Tk smoke assertions that the 7-inch preview cannot change a selected 5-inch firmware target.


### 2026-12-08 — Built-in firmware catalog supports multiple releases

- Replaced the previous one-package-per-panel assumption. The firmware page now has a version selector populated only from the embedded, SHA-256-validated catalog; it is not a file/package picker.
- When several validated releases exist for the detected/selected panel, versions are sorted numerically and the newest is selected by default. The user can switch between bundled releases without browsing for ZIP files.
- Catalog validation is cached for the app session to avoid re-hashing every large firmware ZIP whenever the user changes the target panel or returns to the firmware page.
- Empty catalog remains explicit: no version is fabricated and installation stays disabled. This repository still has no firmware ZIP packages staged, so release build remains gated until actual 3.5″/5″ packages are built.


## Parallel continuation checkpoints — 2026-12-08 (current)

Integrated into horizon-os:
- **PR #3 merged** as `b0c2f2c572aa67930a3bef96471d1eae50cf9d65`: single-window Profile Designer, firmware-derived preview geometry/typography, independent firmware target selection, multi-version embedded catalog UI.
- **PR #8 merged** as `896eb047c2f3d02ce546d5da23333feb0b625792`: shared `EspToolTransport` for firmware preflight/erase/write and Map Studio partition discovery/LittleFS update/readback.
- Both merged workstreams passed Windows CI tests, real Tk smoke, one-file GUI/CLI packaging and frozen GUI/CLI smoke. No physical PDA/USB hardware validation is claimed.

Active work:
1. **PR #11 — `work/offline-exe-v3`**: fail-closed and atomic firmware catalog staging, required 3.5-inch + 5-inch packages, version/panel uniqueness, frozen resource-path checks, and isolated GUI/CLI EXE smoke. Windows CI is running against the integrated base.
2. After PR #11 merges, the changed `.github/workflows/horizon-os-offline-release.yml` should trigger the automated firmware-package + offline installer pipeline. It builds packages from pinned firmware sources, embeds both panels and labels the artifact CI-UNTESTED.

Older draft branches/PRs #4, #5, #6, #7, #9 and #10 were closed after their changes were rebased or superseded. Continue from PR #11; do not resume those old branches.

The checked-in firmware catalog remains empty. A complete package-backed offline installer is not available until the automated release workflow produces a non-empty catalog and the resulting EXE passes the isolated-folder test. A clean network-disabled Windows VM test and physical PDA flash/boot/data-preservation tests remain release acceptance items.

Next work after PR #11: complete the device service protocol (current firmware commands are INFO, RIGHTS and BOOT only; diagnostics, partition/log reporting, profile apply, update/rollback and recovery authorization are still future work), then perform clean offline Windows VM acceptance and hardware tests. Do not mark the 7-inch firmware target supported until its board/panel build and physical validation are completed.


### Protocol continuation branch — 2026-12-08

- **PR #12 — `work/service-protocol-v2-design` (draft)** proposes the HZSC/2 bounded frame contract and adds a host-only encoder/decoder/stream parser with CRC32 and sequence validation. Windows CI passed, including the new protocol tests and frozen application build.
- This is not yet merged or connected to the running app. Device firmware still speaks HZSC/1 INFO/RIGHTS/BOOT. Do not send HZSC/2 frames until the firmware parser and host service transport are implemented and released together.
