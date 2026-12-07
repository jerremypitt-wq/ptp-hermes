> **Superseded architecture note (2026-12-07):** this was the initial, narrower plan to merge Hermes and Horizon as two firmware profiles. The project direction is now one data-driven **Horizon OS** with multiple installable product profiles and one **Horizon Service Center** application. Use [HORIZON_OS_CONFIG_CENTER.md](HORIZON_OS_CONFIG_CENTER.md) as the current source of truth. This document remains as the record of the first repository comparison.

# Unified Firmware and Horizon Service Tool — roadmap

**Status:** Stage 1 started; repository comparison in progress.  
**Canonical development repository:** `jerremypitt-wq/ptp-hermes`  
**Integration branch:** `feature/horizon-os-config-center`

## Goal

Maintain one firmware codebase with two selectable product profiles:

- **Hermes** — current Hermes labels, names, and profile-specific enumerations.
- **Horizon** — current Horizon labels, names, and profile-specific enumerations.

Core behavior, screens, radio stack, storage, diagnostics, and update mechanism must be shared. A fix to shared functionality is implemented once and shipped to both profiles. The profiles are not separate firmware forks.

The desktop maintenance application is named **Horizon Service Tool**. It discovers supported CrowPanel devices, identifies the board/display profile where possible, presents the installed firmware and diagnostics, and installs a selected Hermes or Horizon release.

## Repository inventory — initial findings

- Both repositories use the same pinned `device-ui` revision and Meshtastic-derived source tree.
- Both have their own `platformio.ini`, build scripts, firmware packaging, flasher, and CI workflows.
- Hermes has profile-specific sources under `src/germes/`; Horizon has corresponding sources under `src/horizon/`.
- Both contain a 3.5-inch CrowPanel Advance target, but their build definitions use different board names/macros and are not yet a unified build contract.
- Hermes already documents 3.5/5/7-inch profiles; Horizon currently documents the 3.5-inch target as its supported standalone environment. Build and packaging paths also differ.
- Existing flashers are repository-specific. They should be consolidated into the Service Tool rather than maintained as two product-specific applications.
- This is an initial tree/configuration inspection, not yet a line-by-line behavioral equivalence audit. No application source has been merged or removed in this stage.

## Architecture decisions

1. **One source of truth:** Hermes repository becomes the integration home for the combined firmware and Service Tool. Preserve Horizon's identity as a build/runtime profile, not as a second source tree.
2. **Profile boundary:** expose a small product-profile interface for names, section labels, menu captions, enumerations, branding, and profile defaults. Do not fork shared logic behind profile macros.
3. **Board boundary:** describe each hardware revision/diagonal in a board manifest (display/touch, radio pin map, memory, filesystem/partition contract, supported features). Profile selection and board selection are independent.
4. **Build identity:** every binary embeds product profile, board ID, semantic firmware version, build commit, and service-protocol version.
5. **Compatibility:** Hermes and Horizon packages use the same partition layout and service/update protocol. Normal update preserves NVS and LittleFS; destructive format is a separately confirmed maintenance action.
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

### Stage 5 — Horizon Service Tool MVP
- Windows desktop app first, packaged as a standalone executable.
- Automatic port discovery and reconnect after reboot/USB re-enumeration.
- Device identity, installed OS/profile, board/display, firmware version, radio/storage/voltage diagnostics.
- Select Hermes or Horizon; select a release/channel; compatibility preflight; progress and recoverable error handling.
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

## Questions to resolve before the first firmware migration

1. **Initial hardware scope:** start with the currently tested 3.5-inch CrowPanel Advance only, then add 5/7-inch targets; or include all three in the first unified build?
2. **Firmware distribution:** should Service Tool download signed releases from GitHub automatically, or initially install firmware packages bundled/local to the application?
3. **Profile switch semantics:** when switching Hermes ↔ Horizon, should user data remain shared (same NVS/LittleFS), or should each profile have isolated settings/chat/map storage? The safe default is preserve existing data and avoid automatic formatting.
