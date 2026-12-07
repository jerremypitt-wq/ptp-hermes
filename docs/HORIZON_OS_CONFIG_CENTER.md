# Horizon OS and Horizon Service Center

**Target architecture:** one firmware core, data-driven product profiles, one desktop maintenance/configuration application.

## Product vision

Hermes and the previous Horizon firmware stop being separate firmware products. Their useful behavior and appearance become preset profiles inside one **Horizon OS**. A profile describes the product/game configuration; it does not select a different firmware codebase.

The single desktop application is **Horizon Service Center**. It owns profile design, screen preview, map editing, network configuration, device diagnostics, firmware installation, and profile deployment.

The central rule is:

> One Horizon OS firmware build per hardware model; many installable product profiles per firmware build.

A 3.5-inch board and a 7-inch board still need different hardware-target firmware where their display, touch, radio wiring, and memory differ. Hermes/Horizon-style profiles do not create separate firmware binaries.

## What should be carried forward

### From Horizon

- HorizonMapStudio multi-map projects: up to four tabs, stable tab IDs, JPG maps, start points, and up to 20 georeference anchors per tab.
- The georeference workflow and source project format. Anchors are editor metadata, not game points and not data broadcast to other PDAs.
- The dedicated Horizon boot logo and the distinctive STALKER visual themes.
- Horizon's simple profile defaults and on-device editability of callsign, character name, rank, group, region, and channel assignments.

### From Hermes

- The more mature package validation and flash safety checks, including validation of persistent partition layout before cross-profile deployment.
- Safer persistence patterns: checked text writes, bounded file parsing, preservation of NodeDB/user files on write faults, and no automatic LittleFS format on mount failure.
- The 3.5/5/7-inch build knowledge and board-aware UI metrics.
- Vector icons and scalable RGB-panel typography, plus the ten Matrix/Hermes palette variants.
- Existing multi-map/data editor and tests. Its data model and validation should be compared with HorizonMapStudio before choosing the common implementation.

### Shared behavior to keep once

Both firmware trees have the same menu structure and broadly parallel chat, contacts, dossier, map, configuration, and Meshtastic integration. The common implementation must keep one source of truth for those functions. Differences such as "Группировка" versus "Подразделение" become profile labels, not duplicate UI code.

The Settings entry is reserved by Horizon OS: it is always present, stays at its fixed position, and cannot be renamed, deleted, or replaced by a product profile.

## Configuration model

Keep four separate objects. This is important: mixing game settings with hardware definitions would make profile reuse and automatic board detection fragile.

### 1. Product profile

The profile contains:
- display name, subtitle, and startup screen title/subtitle/logo;
- the seven configurable menu labels and their fixed OS icon identities;
- one or more editable color themes, each with a stable ID and palette tokens;
- dossier rank/access profiles, permission IDs, groups/factions, tags, and POI types;
- initial character name, callsign, rank, and group, plus flags controlling which fields a player may edit on the PDA;
- default network region, modem preset, channel bindings, optional named channel templates, and per-setting on-device editability.

The first version of the machine-readable contract is in `profiles/schema/horizon-profile-v1.schema.json`. Initial data snapshots are in `profiles/examples/`. Rank, group, and POI entries carry explicit `wireCode` values so labels/order can be edited without changing their on-air identity.

### 2. Device-local state

A product profile must not overwrite live player state on every deployment. Keep player name, callsign, chosen rank/group, PINs, favorites, node identity, per-device preferences, and local network adjustments in device state.

Profile defaults seed a new device or a deliberate "apply defaults" action. On an ordinary profile update, match values by stable IDs and retain user edits. If a referenced rank/group has disappeared, require an explicit mapping; otherwise fall back to the least-privileged access profile. Never grant a higher permission level by guessing.

### 3. Map project / map data package

Maps are large and have their own lifecycle. Keep a portable multi-map project (JPG sources, stable tab IDs, start points, editor-only georeference anchors) and export a data package for a selected board. A profile may reference a map project ID, and a deployment workspace may include both profile and map package, but map images should not be embedded in the small profile JSON.

The unified map editor should combine:
- Horizon's georeference anchors and four-tab MapStudio workflow;
- Hermes' map-set editing, stable point IDs, data validation, package checks, and safe LittleFS patch/write/readback process.

Do not upload georeference anchors to the PDA or mesh network unless a separate future feature explicitly requires it.

### 4. Board manifest

Board identity is independent from profile identity. Maintain hardware manifests for:
- CrowPanel Advance 3.5-inch (SPI display/touch configuration and its SX1262 slot wiring);
- CrowPanel Advance 5.0-inch (RGB display and its specific radio/MCU configuration);
- CrowPanel Advance 7.0-inch (RGB display and its specific radio/MCU configuration).

The Service Center first asks a running device for its board ID using the service protocol. USB VID/PID alone is not sufficient to distinguish diagonals. In ROM recovery mode, where application identification is unavailable, the operator must confirm the board model manually. Never infer "3.5/5/7" from a generic ESP32-S3 USB identifier.

## Permissions model

Current code mostly treats a rank as an array index and checks thresholds. This should be replaced with stable permission IDs.

Examples of permission IDs:
- `announcement.publish`
- `map.poi.create_shared`
- `map.poi.delete_any`

An access profile contains a stable ID, a one-byte `wireCode`, display label, level/order, and explicit permission list. `wireCode` is a network identity, not a permission shortcut: UI and authorization code asks whether the active profile has a capability; it must not compare the text label or assume that a rank name has a fixed index. Wire codes are unique within each list and are never silently reused for a different meaning.

The initial examples preserve the currently documented/commented behavior:
- Horizon: Veteran and Master can publish announcements.
- Hermes: Officer and Commander can publish announcements and shared map points; Commander can delete other authors' shared map points.

These are migration baselines, not a closed permission catalog. The current HZ/GM dossier beacons transmit rank/group as numeric fields, and POI-delete messages include a numeric rank. The old handlers validate rank as 0..3 and group as 0..9; the HZ and GM prefixes are separate. Thus profiles cannot safely invent independent numeric meanings without a protocol change.

The Horizon OS protocol must version these messages and include a compatibility fingerprint generated by Service Center from the wire-code mappings, permission sets, and POI semantics. Nodes must not apply authorization-sensitive messages when the sender's fingerprint differs. Display-label-only edits can remain compatible; changing a code mapping or permissions changes the fingerprint. The desktop tool generates this value; users do not edit it manually.

Before removing the old checks, audit every permission gate in the full codebase and add regression tests.

## Theme model and preview

A theme is a named set of semantic color tokens rather than a hard-coded C++ palette index. The editor should expose at least:
- screen background;
- panel and nested-panel surfaces;
- borders;
- accent and text-on-accent;
- primary and muted text;
- incoming/outgoing message surfaces;
- danger and success colors;
- header and tile colors.

Optional danger-text tokens are supported for themes that need explicit contrast. The preview should show the same device UI components: main menu, status bar, chat bubbles, list, dossier card, dialog, warning/success states, and keyboard/input field. Add contrast checks and warn before deployment when text becomes unreadable.

Themes have stable IDs so that an update can preserve a device's selected theme even if the order changes. Deleting a theme selected on a device requires choosing a replacement.

## Network profile

The editor should prepare:
- LoRa region code and modem preset;
- channel names/roles and optional PSK values;
- bindings for general chat, group chat, and announcements;
- whether each setting is locked or editable from the PDA.

The PDA remains able to adjust fields marked editable. The Service Center must validate region codes against the firmware's supported Meshtastic enum values and clearly display a region warning; it must not silently change a selected region. Never silently replace channel keys during a profile update.

## Horizon Service Center application

Proposed workspaces in one desktop application:

1. **Profile editor** — profile library, create/duplicate/rename/delete, versioning, import/export.
2. **Screen designer** — live device-frame preview; navigation into each screen; click a menu tile or UI element and edit its label/theme properties in a side inspector. Settings remains a fixed OS screen.
3. **Themes** — create, clone, edit, reorder, and delete palettes with immediate preview.
4. **Dossier** — edit rank/access profiles, permissions matrix, groups/tags, POI types, default player identity, and on-device editability.
5. **Map Studio** — full multi-map editor and map-data deployment.
6. **Network** — region, modem preset, channel preparation, and editability policy.
7. **Device** — USB discovery, board identification, firmware/profile versions, diagnostics, logs, storage status, backup, profile deployment, OS firmware update, and ROM recovery.

The application should be Windows-first because the existing build/field workflow is Windows-based. Keep the profile format and device protocol platform-neutral so a later Linux/macOS client is possible.

## Firmware and deployment model

The firmware core is common. Build variants exist only for real hardware differences, such as 3.5-inch SPI versus 5/7-inch RGB.

A device stores an active product profile plus a separate device-local state. The Service Center installs a profile package through the device service protocol. It should not need to reflash the application for label, color, dossier template, startup artwork, or channel-default changes.

The existing direct ROM/esptool writer remains the recovery path for corrupted application/bootloader/partition states. Normal profile deployment should use a versioned USB service protocol and atomic data replacement. Normal firmware updates should use the inactive OTA application slot when the physical partition layout supports it. The exact runtime profile storage/parser format must be selected after measuring RAM/flash use on the 3.5-inch device; the profile authoring format remains versioned JSON.

Package checks must cover profile schema version, core/service-protocol compatibility, all asset paths and hashes, board compatibility for map/data images, and package integrity. Before changing active data, save a verified backup and keep the prior active profile until the new one validates.

## Data migration and non-negotiable safety

- Migrate `/horizon.cfg` and `/germes.cfg` into one versioned Horizon OS device-state format. Read legacy keys and map old theme/rank/group IDs; do not delete legacy files until the converted state has been read back and verified.
- Keep existing map/user data in `/hzmap` and `/gmmap` readable during the transition. A later canonical map directory may be introduced only with a copy/verify/rollback migration.
- Preserve NVS, LittleFS, chats, maps, favorites, node identity, time state, and radio settings during ordinary firmware/profile updates.
- No automatic LittleFS format on mount failure.
- No automatic full erase during profile switch.
- No firmware or data package may be written to a board model it does not explicitly support.
- Back up before replacing profile/map data and verify the bytes after writing.
- Unknown permission IDs must not create privileges; unknown required core capabilities must block deployment with an explanation.

## Delivery stages

### Stage 0 — Define the profile contract (started)
- Create the v1 JSON Schema.
- Add source-derived Horizon and Hermes baseline profile examples.
- Add a validator and regression tests.
- **Exit:** both examples validate; cross-references and unique IDs are checked.

### Stage 1 — Profile extraction and legacy migration
- Move current labels, rank/group/POI lists, palettes, boot text/logo references, network defaults, and on-device editability into profile data.
- Audit every rank/index permission check and replace it with capability checks.
- Define migration from both legacy config files and old map directories.
- **Exit:** the 3.5-inch firmware can load either baseline profile and preserve device-local state.

### Stage 2 — Single Horizon OS firmware core
- Consolidate duplicate UI/view/config/store/map code incrementally.
- Keep one radio/Meshtastic integration and one timekeeping/diagnostics path.
- Keep board-specific display/touch/radio drivers behind board manifests and HAL interfaces.
- **Exit:** one codebase builds with Horizon STALKER and Hermes Field data profiles; shared regression tests pass.

### Stage 3 — Board matrix
- Make the CrowPanel Advance 3.5-inch ESP32-S3 the first integration target.
- Add/verify the older 5-inch and 7-inch ESP32-S3 manifests and builds from the same source base; the 5-inch target requires selecting the correct SX1262 pinout revision.
- Treat newer ESP32-P4 Advance panels as separate board families and add them only as separate targets after the P4 firmware/display/radio stack is ported.
- **Exit:** each board has explicit identity, partition compatibility, tested UI metrics, and a known-good artifact.

### Stage 4 — Profile runtime and device protocol
- Add profile loading, validation, active-profile switching, local overrides, and atomic replacement.
- Add USB HELLO/IDENTIFY, GET_DIAGNOSTICS, GET_PARTITIONS, GET_LOG, BACKUP, INSTALL_PROFILE, REBOOT, and OTA commands.
- **Exit:** switching profiles does not reflash firmware and preserves device-local data.

### Stage 5 — Horizon Service Center profile and screen designer
- Desktop profile library and form editors.
- Clickable device preview, live palette switching, navigation label editing, and profile validation.
- **Exit:** create/duplicate/edit/export and install a profile on a 3.5-inch device.

### Stage 6 — Map Studio and network editor integration
- Merge the two map editors and package formats.
- Add network-profile editor with validation and per-setting on-device editability.
- **Exit:** create map/network packages and deploy them without erasing unrelated user data.

### Stage 7 — Diagnostics, firmware service, release
- Device diagnostics, logs, backups, firmware installation, OTA rollback, and ROM recovery UI.
- Release channel and offline/local package support.
- **Exit:** one Service Center can identify, configure, diagnose, update, and recover all supported CrowPanel variants.

## Current implementation status

- A dedicated integration branch has been created: `feature/horizon-os-config-center`.
- Stage 0 profile contract is implemented: JSON Schema v1, two source-derived baseline profiles, bundled Horizon boot logo, semantic validator, and GitHub Actions validation workflow.
- Initial board manifest contract and a source-audited CrowPanel Advance 3.5-inch ESP32-S3 manifest are added. The board validator explicitly requires manual selection in ROM mode, treats USB VID/PID as hints only, and blocks flashing until the build and hardware are verified.
- Existing Hermes sources confirm three older ESP32-S3 panel variants (3.5-inch SPI 480×320; 5/7-inch RGB 800×480). The 5-inch source contains multiple SX1262 CS/BUSY pinout variants, so it must not be auto-flashed from the diagonal alone.
- Newer ESP32-P4 Advance 5/7-inch models are distinct targets; the newer 7-inch P4 panel is 1024×600 MIPI-DSI, unlike the older ESP32-S3 7-inch 800×480 RGB target.
- Profiles now have stable IDs and unique one-byte `wireCode` values for rank profiles, groups, and POI types. Labels can be edited without changing on-air identity.
- The profile validator checks reserved Settings navigation, theme and entity IDs, cross-references, channel slots, PSK base64, asset-path safety, bundled asset existence, optional SHA-256 integrity, and wire-code uniqueness/range.
- Latest profile-only code-bearing CI run: both example profiles validated and all 12 profile host regression tests passed (7 December 2026). Board-manifest validation and tests have since been added to the same workflow; their combined run is pending.
- No firmware source modules have yet been consolidated; runtime profile loading, migration from legacy settings, permission-gate conversion, the new wire protocol, 5/7-inch board manifests, the desktop GUI, and real-device testing remain pending.
