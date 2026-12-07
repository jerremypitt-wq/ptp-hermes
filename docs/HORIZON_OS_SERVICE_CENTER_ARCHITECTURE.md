# Horizon OS + Horizon Service Center — product architecture

**Decision direction:** one Horizon OS codebase; Hermes and Horizon become distributable configuration profiles, not separate firmware forks. The desktop application is **Horizon Service Center** (working product name; supersedes the earlier “Horizon Service Tool”).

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
- **Board profile**: physical CrowPanel model/revision, display/touch, radio pinout, memory, supported hardware features and partition contract.
- **User/game profile**: section labels/order, theme set, dossier presets and permission defaults, boot splash branding, network defaults, and references to map content.

Changing a user/game profile should normally not require rebuilding or reflashing the OS. The Service Center deploys a validated profile bundle to the device. Firmware updates remain a separate operation.

Hermes and Horizon are migrated into two prebuilt profile bundles shipped with Horizon Service Center. They can then be edited, cloned, renamed, and exported. Existing settings are migrated carefully; their original values and permission semantics must be preserved.

## Profile Designer

A desktop window should resemble the device's actual UI. The central preview renders the current screen; a navigation tree allows the user to enter sections and select individual widgets or settings. An inspector panel edits the selected item. Preview dimensions can switch between supported board layouts.

### Profile-editable areas

- **Navigation:** names, icons where supported, order, visibility, and profile-defined sections. The OS Settings section is reserved, fixed, and cannot be renamed, deleted, or moved into a user-defined section.
- **Themes:** add/clone/delete/edit named themes; background, surface, accent, primary/secondary text, status colors, and other supported semantic color tokens. Validate contrast and fall back safely for missing tokens. Built-in/system theme must remain available.
- **Dossier:** add/edit/delete role/access presets, configure permission bits and labels, default callsign/name, and allow the device user to edit personal fields unless explicitly locked by policy. Permissions must be mapped by stable IDs, not display strings or array positions.
- **Boot screen:** profile title, subtitle, optional logo/image, and layout. Validate asset dimensions, format, size, and display compatibility.
- **Network:** region and preconfigured channel definitions/defaults. Applying a profile sets defaults but must not silently overwrite channels or user changes already made on the device. Provide explicit policy: “set defaults only” (normal) or “replace network configuration” (separate confirmed action).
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

- Region selection constrained by supported radio configuration.
- Channel list editor with names, roles, keys/settings where supported, order and default selection.
- Validation against firmware/radio constraints.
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
- Profile bundle includes schema version, profile ID, human-readable name, minimum OS version, supported board IDs, required capabilities, content hashes and migration metadata.
- Apply profiles atomically: stage → validate → backup current configuration → commit → confirm; revert if validation or activation fails.
- Profile changes do not erase NVS/LittleFS. Firmware updates preserve user data. Destructive reset/format is a separate explicit maintenance command.
- Separate immutable OS defaults, profile defaults and user overrides. Precedence: OS safety constraints → profile defaults → user-editable overrides (except explicitly locked policy fields).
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
- Test 3.5-inch target first; then add 5-inch and 7-inch manifests/builds as hardware availability permits.
- Regression tests for profile switching, data preservation, OTA interruption/rollback, map compatibility and channel behavior.
- Package Service Center for Windows; keep offline package install and recovery.

## First deliverables

1. This product architecture document.
2. A file-by-file migration/reuse report for existing Hermes and Horizon modules, including their map editors and flashers.
3. Draft JSON schema and sample Hermes/Horizon profile bundles.
4. Build/board matrix and regression checklist.

No application source has been merged as part of this architecture commit. The next code change should be a small, testable foundation (metadata/schema and profile identification), not a wholesale directory copy.
