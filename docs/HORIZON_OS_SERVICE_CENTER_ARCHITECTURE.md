# Horizon OS + Horizon Service Center — product architecture

**Confirmed direction:** one Horizon OS codebase; Hermes and Horizon become built-in, editable, distributable configuration profiles, not separate firmware forks. The desktop application is **Horizon Service Center**.

## Product model

```
Horizon Service Center (desktop)
  ├─ Profile Designer (live firmware preview + configuration editors)
  ├─ Map Studio (full map authoring and validation)
  ├─ Network Profile Editor
  ├─ Device Service / Diagnostics
  ├─ Firmware & Profile Deployment
  └─ Profile library / import-export / versioning
            │
            ├── USB service protocol (running device)
            └── ROM recovery transport (unresponsive device)
                       │
Horizon OS (single firmware source tree)
  ├─ Shared runtime and UI
  ├─ Fixed OS Settings section (not renamable/removable)
  ├─ Profile engine + validated configuration
  ├─ Board capability layer (Advance 3.5 / 5 / 7)
  └─ Safe storage and OTA service
```

## Important separation: firmware, board, and profile

These are three independent concepts:

- **Firmware build**: Horizon OS code/version and service-protocol compatibility.
- **Board/build target**: physical CrowPanel model/revision, display/touch, radio pinout, memory, hardware features and partition contract. The target is selected independently when building/flashing.
- **User/game profile**: section labels/order, theme set, dossier presets and permission defaults, boot splash branding, initial network-configuration values, and references to map content. A profile is not bound to a diagonal or board ID.

Changing a user/game profile should normally not require rebuilding or reflashing the OS. The Service Center deploys a validated profile bundle to the device. Firmware updates remain a separate operation.

Hermes and Horizon are created immediately as two built-in profile bundles shipped with Horizon Service Center. Both are editable, clonable and exportable; custom profiles can also be imported/exported. Existing settings are migrated carefully; their original values and permission semantics must be preserved. Any profile can be applied to any supported diagonal (3.5, 5 or 7 inches) and supported board build; profile portability must not depend on preview geometry.

## Profile Designer

A desktop window should resemble the device's actual UI. The central preview renders the current screen; a navigation tree allows the user to enter sections and select individual widgets or settings. An inspector panel edits the selected item. Preview mode can switch independently between 3.5-inch portrait, 3.5-inch landscape, 5-inch and 7-inch layouts. This is only a visual preview of the same profile settings and does not bind or restrict the profile to that display.

### Profile-editable areas

- **Navigation:** names, icons where supported, order, visibility, and profile-defined sections. The OS Settings section is reserved, fixed, and cannot be renamed, deleted, or moved into a user-defined section.
- **Themes:** add/clone/delete/edit named themes; background, surface, accent, primary/secondary text, status colors, and other supported semantic color tokens. Validate contrast and fall back safely for missing tokens. Built-in/system theme must remain available.
- **Dossier:** add/edit/delete role/access presets, configure permission bits and labels, default callsign/name, and allow the device user to edit personal fields unless explicitly locked by policy. Permissions must be mapped by stable IDs, not display strings or array positions.
- **Boot screen:** profile title, subtitle, optional logo/image, and layout. Validate asset dimensions, format, size, and display compatibility.
- **Initial network setup:** region, hop count, transmit/airtime setting, node type and channel configuration. These are configuration values for initial setup; channels remain editable on the device. Do not add hardware-capability or hardware-limit editors to this profile area.
- **Map assets:** profile can reference a map package or map collection, but map authoring is a separate full-featured Map Studio.

### Live preview and editing model

Use a versioned declarative schema for UI/profile metadata. The preview and firmware must consume the same schema/token names; avoid a hand-drawn mock that diverges from the real device. Where actual LVGL screens cannot be rendered directly on desktop, build a faithful preview renderer driven by the same component descriptors and style tokens, and mark hardware-only widgets accurately.

Edits are staged in a working copy. Validate on save/export and again on device before applying. Provide undo/redo, profile duplication, import/export, and schema migration.

## Map Studio

Map Studio is a standalone workspace within the Service Center, not a few profile fields. Planned capabilities:

- create/open map projects and edit map layers/features;
- place and edit POIs, labels, regions, paths and other supported map primitives;
- import/export supported source formats and package format;
- coordinate/grid controls, zoom/pan, selection, snapping and undo/redo;
- asset validation, bounds/size checks, preview at device resolution;
- package maps separately from OS firmware and profile configuration;
- safe update of map data without formatting or replacing unrelated user storage.

The existing Hermes/Horizon map editing and multi-map tools should be audited and reused before designing a replacement. Preserve their proven data formats and workflows where practical.

## Network Profile Editor

- Initial setup fields: region, hop count, transmit/airtime, node type and channel configuration.
- Channel settings remain user-editable on the device after profile application.
- Do not expose hardware restrictions or hardware-limit configuration in this editor.
- Exportable network profile and clear preview of what will change.
- Device-side channels remain editable; Service Center should distinguish “profile defaults” from “live device configuration.”
- Secret/channel-key handling must avoid writing credentials to logs or unprotected profile exports. Ask for explicit inclusion when exporting secrets.

## Device Service, diagnostics and flashing

One device workflow:

1. Discover supported USB devices and reconnect after port changes.
2. Handshake with Horizon OS service protocol; read board ID, display profile, firmware version, active profile, protocol version and capabilities.
3. Display health/diagnostics: radio state, storage and filesystem status, battery/voltage when hardware supports it, uptime, logs, partition summary and error counters.
4. Let the user select firmware release and/or profile bundle.
5. Preflight compatibility and preservation policy before any write.
6. Apply profile data transactionally; verify hash/schema; reboot or reload safely.
7. Firmware update writes the inactive OTA slot where supported, verifies the image, switches boot target and confirms successful boot/rollback.
8. Keep ROM/esptool recovery for a corrupted or non-responsive app.

The 3.5/5/7 model should be automatically identified by a firmware handshake and stable board ID. In ROM recovery, if the device cannot report its board ID, Service Center must require a verified stored identity or manual board selection; it must not guess from generic ESP32-S3 USB VID/PID.

## Configuration and data safety

- Use stable IDs for menu sections, permission capabilities, theme tokens, channels and map assets; labels are localization/profile data only.
- Profile bundle includes schema version, stable profile ID, human-readable name, minimum compatible OS/schema version, content hashes and migration metadata. Do not embed a diagonal/board binding as a profile requirement.
- Apply profiles atomically: stage → validate → backup current configuration → commit → confirm; revert if validation or activation fails.
- Profile changes do not erase NVS/LittleFS. Firmware updates preserve user data. Destructive reset/format is a separate explicit maintenance command.
- Separate immutable OS defaults, profile defaults and user overrides. Precedence: OS-required validity rules → profile defaults → user-editable overrides (except explicitly locked policy fields). Board selection remains a separate build/flash decision, not a profile restriction.
- Include a profile backup before applying and a “restore previous profile” action.

## Implementation stages

### Stage A — Product and source audit (in progress)
- Finish detailed Hermes/Horizon code, data-format, map-tool, build and partition comparison.
- List reusable modules and profile differences.
- Freeze a migration baseline and test inventory.

### Stage B — Horizon OS foundation
- Establish canonical firmware repository and build identity.
- Define board manifest/capability interface and product-profile schema.
- Convert Hermes/Horizon branding and labels into profile bundles.
- Preserve rank/access semantics and legacy settings through migration.

### Stage C — Profile runtime on device
- Implement schema parser/validator, staged apply, persistence, user override rules and rollback.
- Expose profile identity/capabilities through USB service handshake.
- Add profile export/import format and test fixtures.

### Stage D — Service Center shell + device service
- Desktop app shell, device discovery, identity, diagnostics/logs, safe firmware updater and recovery.
- Build the unified release/package format.
- Implement profile deploy and restore.

### Stage E — Profile Designer
- Device-like navigation preview and inspector.
- Menu editor, themes, dossier/access editor, boot screen and network profile editor.
- Built-in Hermes/Horizon profile bundles and cloning/custom profiles.

### Stage F — Map Studio integration
- Reuse/audit existing map editors; consolidate into one Map Studio.
- Add full project workflow, validation and map package deployment.

### Stage G — Board expansion and release
- Test 3.5-inch target first; then add 5-inch and 7-inch manifests/builds as hardware availability permits. The same portable profile must be usable across all supported diagonals; the selected build target is independent
- Regression tests for profile switching, data preservation, OTA interruption/rollback, map compatibility and channel behavior.
- Package Service Center for Windows; keep offline package install and recovery.

## Confirmed product decisions

1. Profiles are portable/exportable and are not tied to diagonal or board selection.
2. Initial built-in profiles: **Hermes** and **Horizon**; both are editable and exportable, and custom profiles can be created.
3. Profile Designer preview modes: 3.5-inch portrait, 3.5-inch landscape, 5-inch and 7-inch. Preview is visual only.
4. Initial network setup fields only: region, hop count, transmit/airtime, node type and channel configuration. Channels remain editable on-device. No hardware-limit configuration is exposed in profiles.
5. The OS Settings section remains fixed and cannot be renamed or removed.

## First deliverables

1. This product architecture document.
2. A file-by-file migration/reuse report for existing Hermes and Horizon modules, including their map editors and flashers.
3. Draft JSON schema and sample built-in, editable/exportable Hermes and Horizon profile bundles.
4. Build/board matrix and regression checklist.

No application source has been merged as part of this architecture commit. The next code change should be a small, testable foundation (metadata/schema and profile identification), not a wholesale directory copy.


## Development status log

### 2026-12-07 — Service Center foundation and Map Studio audit

- **Profile storage foundation:** implemented in `tools/service_center/horizon_profiles.py` with host tests. This is a storage/validation backend only; it is not yet the Profile Designer UI, full JSON Schema validator, device deployment or NVS/LittleFS integration.
- **Map Studio source audit:** completed and recorded in [MAP_STUDIO_MIGRATION_AUDIT.md](MAP_STUDIO_MIGRATION_AUDIT.md). The legacy Horizon Map Studio is not safe to copy wholesale: the two repositories have incompatible multi-map `.hzmap` archive layouts under the same numeric format version. The Hermes model remains canonical; Horizon georeference anchors will be imported as desktop-only project metadata.
- **Windows packaging and host regression:** passed on commit `f653cdf6c0477adfbb77589153ee8e1618878269`. Radio-boundary host/sanitizer workflow also passed on that commit.
- **Firmware build matrix:** Panel 35 and Panel 50 builds were still running in workflow `47874627931` at the time of this log. Neither build is marked passed here. 7-inch build remains deferred.
- **Not tested on hardware:** PDA service protocol, map upload, georeference behavior on actual devices and storage preservation during a real deployment.

**Next implementation gate:** complete format-aware legacy map import and round-trip tests before changing the editor UI or uploader.


### 2026-12-07 — Map migration implementation checkpoint

The Map Studio audit has moved into implementation. The canonical Hermes map project now has a v3 archive writer and format-aware readers for old Hermes v2, original single-map projects, and legacy Horizon multi-map v2. WGS84 anchors are retained in the desktop project model only. Host migration tests have been added; the Windows host regression test step passed on the migration commit. Windows packaging and simulated radio/map checks remain in progress. The GUI georeference editor and Service Center shell integration are still outstanding.


### 2026-12-07 — Map Studio georeference editor

The existing Hermes map editor now has a dedicated WGS84 georeference mode. Anchors are stored with the desktop map project and are intentionally excluded from PDA deployment packages. The real-Tk smoke test now exercises anchor creation and persistence. CI verification of this UI change is pending; it is not yet a full Service Center shell integration.


### 2026-12-07 — Single-app Map Studio integration

The official product GUI is now the **Сервисный Центр Горизонт**. Map Studio is created as a child window from the main Tk root, shares the main COM-port and baud controls, reports through the main log/progress queue, and uses a background worker for map upload. Concurrent writes are blocked. The main window asks before closing if Map Studio contains unsaved work.

The Windows package now contains one GUI executable (`HorizonServiceCenter.exe`) plus an optional console recovery utility (`HorizonServiceCenter-CLI.exe`). The separate Map Studio GUI executable has been removed from the product build. The old `map_editor_app.py` is retained only as a developer entrypoint.

Windows host/Tk tests, frozen GUI self-test and package build passed on run 47880309478; the later unsaved-close guard tests passed on commit 12676b63d8ae4614d2ff85316567b1852652c366. The final small log formatting change is undergoing another CI run. Firmware CI builds for Panel 35 and Panel 50 passed; no 7-inch build or hardware test was performed.

**Remaining M4 item:** the firmware flasher and map uploader still have separate worker implementations. Consolidate them behind one shared device-service abstraction before calling the integration complete.


### 2026-12-07 — Shared device worker foundation

Both firmware flashing and Map Studio deployment now inherit the same `DeviceWorker` base from `tools/service_center/device_service.py`. It owns the worker thread, stdout/stderr capture, exception logging and final GUI queue event. Completion is emitted after the global output streams are restored. The application still allows only one active worker and shares COM/baud selection.

This is a worker/lifecycle consolidation, not yet a complete transport consolidation: firmware flashing still calls the existing `flasher`/ `data_update` APIs, while direct map deployment calls `editor_data.upload_project`. Unifying port resolution and transport adapters is the next M4 task.

Windows host/Tk tests, one-file GUI and CLI builds, frozen self-test and CLI smoke test passed on run 47882023475. Firmware build jobs for Panel 35 and Panel 50 are running on the same source commit; 7-inch remains deferred.


### 2026-12-07 — Shared device-operation infrastructure

The Service Center now has a shared worker/event base and a shared serial-port resolver. Both firmware flashing and Map Studio use the same worker lifecycle, GUI queue protocol, exception reporting and port selection. The selected USB VID is propagated into esptool arguments for both direct map upload and packaged map-data updates; this preserves the existing ESP32-S3 USB Serial/JTAG reset-mode choice.

The transport implementation is not yet fully unified: the firmware worker still delegates to flasher and data_update, while Map Studio delegates to editor_data.upload_project. A higher-level DeviceService facade for these operation adapters remains the next task.

Windows host/Tk and frozen package tests passed on run 47883288678 at commit e3d066b891a73d18cae7c20b9755c453fd227c31. Follow-up regression coverage for VID propagation is running in 47883584610. No physical device operation is claimed.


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


### 2026-12-07 — Service Center desktop visual shell

The legacy flasher window has been reorganized into a modern desktop shell with a graphite/teal palette, Segoe UI typography, persistent left navigation, an Overview dashboard, and a dedicated Firmware workspace. Package selection, USB connection, destructive-operation options, progress and logs are now grouped into separate visual cards. The Overview dashboard reflects serial-port discovery and the latest operation state.

Map Studio continues to open as a child window in the same process and uses the existing shared worker/port/log pipeline. Navigation entries for Profile Designer and Diagnostics are present but disabled until those screens are implemented; this is intentional and must not be interpreted as feature completion.

A real-Tk smoke test now checks Overview/Firmware navigation in addition to the existing Map Studio interaction tests. Windows GUI/package CI is running in [47886996917](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/47886996917). No firmware behavior or device protocol was changed in this UI-only slice.


### 2026-12-07 — Profile Designer UI foundation

The Service Center now has a dedicated Profile Designer page. It loads the built-in Hermes/Horizon definitions as copies, edits the menu and branding, selects a theme/variant, edits the active accent color, and shows a diagonal-independent PDA menu preview. The fixed OS Settings section is rendered as a protected system item at its reserved position and is not part of the editable menu collection.

Saving creates a custom JSON profile through the existing validation/atomic-save backend; export creates a portable .hprofile package. The editor does not deploy to a device or modify NVS/LittleFS. The current slice does not yet include import UX, logo/asset editing, the full permission editor, or device deployment. Diagnostics remains unavailable until implemented.

Real-Tk smoke coverage now includes Profile Designer construction, section add/remove, and the fixed-section invariant.
### Profile Designer — dossier defaults (2026-12-07)

The desktop Profile Designer now edits the profile's initial dossier values (`callsign`, `characterName`, `rankId`, `groupId`). Rank and group selectors are populated from the selected profile's `rankOptions` and `groupOptions`; this preserves the independent Hermes/Horizon vocabularies. Validation bounds callsign and character name to 39 characters and rejects references to unknown rank/group IDs.

This only defines defaults used when a new dossier is initialized. It does not rewrite existing device dossiers and is not an authorization mechanism. Legacy `accessProfiles.permissions` remain non-authoritative until organizer-signed grants are implemented and verified on-device.

### Portable profile package lifecycle (2026-12-07)

The Windows one-file Service Center bundles the built-in `profiles/` directory as application data. In frozen mode, the profile loader resolves that directory from PyInstaller's `_MEIPASS`; source mode continues to resolve it from the repository root. This keeps built-in Hermes/Horizon profiles available in both execution modes.

`.hprofile` import validates the profile and every declared asset/hash before extraction. It extracts into a temporary sibling directory and atomically renames the completed directory into a destination that must not already exist. The desktop editor imports the validated profile into the custom profile store, preserving relative asset paths under `<Profiles>/<profileId>/assets/`; export uses that same asset root.

Profile package operations do not apply a profile to a connected PDA. They only read/write desktop profile files. Applying profiles to devices remains a separate future service-protocol stage and must preserve NVS/LittleFS and device-side data.


## Implementation status — 2026-12-08

- The Profile Designer, Map Studio and rank/group dictionary editor are hosted in the same Service Center window; the dictionary editor is a tab in Profile Designer, not a detached Toplevel window.
- Preview logical framebuffers follow the firmware board metrics: 3.5-inch portrait 320×480, 3.5-inch landscape 480×320, and both 5-inch and 7-inch landscape 800×480. The 7-inch option is preview-only; the current firmware build/catalog intentionally supports 3.5-inch and 5-inch targets only.
- Preview layout and typography are checked against HorizonBoard::uiFor(), HorizonUI menu/status/chat builders and HorizonTheme font tiers. It remains a faithful desktop renderer, not a direct LVGL runtime; current interactive screen previews cover the main menu and chat, while other firmware screens still need dedicated renderers.
- Firmware target selection is a separate control from Profile Designer preview. A live service handshake locks the target to the detected panel; for first installation without a handshake, the user selects 3.5-inch SPI or 5-inch RGB explicitly. Changing preview geometry cannot change the firmware package.
- The firmware page reads a hash-validated embedded catalog and supports multiple bundled versions per panel, defaulting to the newest numeric version. The current repository catalog has no firmware ZIPs yet; a production offline release is gated until real 3.5-inch/5-inch packages are staged.
- A one-file Windows EXE build and frozen GUI/CLI smoke have passed on an earlier UI-branch commit. The latest typography, target-selection and multi-version catalog changes are undergoing a fresh Windows CI run; no clean offline-VM or physical-device claim is made.


## Current USB service protocol implementation — 2026-12-08

The firmware-side service endpoint is currently a small line-oriented HZSC/1 command parser in src/horizon/HorizonUsbService.cpp. It runs on native USB Serial/JTAG at 115200 baud when HORIZON_UI and USB CDC mode are enabled. Commands are newline-terminated ASCII; the firmware uses a 64-byte command buffer and silently drops overlong/unknown commands.

Implemented commands:
- INFO — returns panel ID and firmware version. The host accepts panel IDs 35 and 50; unknown/unsupported IDs do not authorize a flash target.
- RIGHTS — accepts exactly four comma-separated masks (0..15), validates the rank count/known permission bits and persists them through HorizonConfig::save(). Host retries while USB is re-enumerating.
- BOOT — returns READY, waits briefly for the host to close the port, sets the ESP32-S3 ROM download boot bit and restarts.

The desktop host opens the native USB port with DTR/RTS disabled, sends the line commands, validates the response and closes the handle. These commands are control-plane operations; the separate EspToolTransport owns ROM-loader read/erase/write commands.

Not implemented yet: protocol negotiation/version capability response, framed payloads, sequence/request IDs, CRC, bounded diagnostic/log streams, GET_DIAGNOSTICS, GET_PARTITIONS, GET_LOG, full profile transfer/application, OTA begin/data/finish, rollback state, authenticated recovery authorization and explicit device-side operation status. The current line protocol is not a general-purpose update protocol and must not be described as complete diagnostics or safe-recovery support.

Next protocol stage should introduce a versioned, bounded frame format and host simulator/tests before enabling new firmware commands. Preserve NVS/LittleFS on normal updates; destructive recovery must remain a separate explicit operation with a device/board compatibility check.

## USB identity and the dossier catalog — 2026-12-10

The running HZSC/1 device reports its applied profile and may return the
32-byte **public** Meshtastic key as hexadecimal in `INFO`. The Service Center
derives its SHA-256 fingerprint, displays it in Overview and rechecks the
selected device on the open serial connection before writing a profile,
provisioning a character or asking the device to enter ROM for a map update.
Older devices still report panel/version and may report a node number.
The host compares the fields the selected device actually supplied.

This identifies the USB target. Authorization of network actions still depends
on the separately verified MeshPacket signature and organizer grant.
[Game authorization protocol](GAME_AUTHORIZATION_PROTOCOL.md)
