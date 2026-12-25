# Unified firmware migration audit (Stage 1)

**Snapshot reviewed**
- Hermes: `ptp-hermes`, integration branch baseline `310cd69024d07b7188bb3630f7e8d6ca04bc002e`
- Horizon: `pda-horizon`, `master` baseline `5cd3fcbba45924c12eabe6c2f344db992b60a2ff`

This is a repository/configuration audit. It does not claim both firmware binaries have been built or tested on hardware.

## Findings

### Common foundation

Both projects pin the same `jerremypitt-wq/device-ui` revision and build on the Meshtastic firmware source tree. They have parallel custom UI modules and firmware overlay scripts rather than completely independent protocol stacks.

The following areas are structurally parallel and are candidates for consolidation:
- configuration and user preferences (`HorizonConfig` / `HorizonConfig`);
- display driver wrapper (`HorizonDisplay` / `HorizonDisplay`);
- theme/palette APIs;
- profile strings and labels;
- custom UI feature modules;
- build orchestration, package creation, and Windows flasher.

### Differences that are not just labels

1. **Build/overlay contract**
   - Hermes overlay is panel-aware and maps 35/50/70-inch-class targets to separate PlatformIO environments.
   - Horizon overlay currently targets its 3.5-inch environment and applies Horizon-specific patches into the cloned Meshtastic tree.
   - Overlay scripts have different safety patches and backup suffixes. They must be merged deliberately; replacing one with the other risks losing safety behavior.
   - Hermes and Horizon build/package scripts use different environment selection, output naming, and panel metadata.

2. **Profile data**
   - Both string headers contain corresponding rank/group/POI/theme counts and UI glyph constants.
   - Counts and indices are not assumed interchangeable: Hermes has a different rank permission index and theme count/default than Horizon.
   - Horizon has 7 theme entries; Hermes has 5 standard themes plus additional panel/appearance logic in its theme implementation. Theme selection and persisted indices need a compatibility migration, not a simple array substitution.
   - Both define region/preset/role/timeout data types, which can likely become shared schema with profile-owned values.

3. **Theme implementation**
   - APIs overlap (palette, screen/panel/field/button/tile/header/label/list/keyboard styling), but Hermes has additional vector icon and panel RGB/matrix behavior and a recursive recolor path.
   - Horizon has its own palette and a terminal-mode special case.
   - Consolidate shared LVGL styling primitives first; retain profile-specific palettes/appearance behavior as data or explicit capabilities. Do not delete the richer Hermes paths merely because the class names look similar.

4. **Display/hardware**
   - Both have an isolated display implementation to prevent LovyanGFX namespace collisions with device-ui generated fonts.
   - Hermes exposes extra panel control functions (brightness, backlight, dimensions, ready/asleep state) used by its broader panel support.
   - The common board layer must describe panel/touch/radio/memory and expose capabilities; profile selection must not control GPIO wiring.

5. **Service tools**
   - Both GUI flashers share the same general workflow (package + serial port + flash), but their safety and validation logic are not identical.
   - Hermes flasher has stricter package path/layout/partition checks and validates the persistent partition contract for cross-profile switching.
   - Horizon flasher has a simpler code path and its own UI/packaging.
   - Preserve the stricter validation behavior and add tests before retiring either flasher. The unified Service Tool should consume a common package manifest and service protocol.

## Proposed merge model

```
Horizon Service Tool (desktop)
        | common USB service protocol
        v
Firmware core (Meshtastic/device-ui integration, UI/runtime, storage, radio)
        |
        +-- Product profile: Hermes (brand strings, enum labels, appearance defaults)
        +-- Product profile: Horizon (brand strings, enum labels, appearance defaults)
        |
        +-- Board profile: CrowPanel Advance 3.5 / 5 / 7 (independent of OS profile)
```

The product profile and board profile must be orthogonal. E.g. Hermes-35 and Horizon-35 use the same hardware contract and update mechanism.

## Migration sequence recommended from this audit

1. Define canonical profile/board metadata and shared package manifest; do not move large source trees yet.
2. Add profile metadata to the common firmware build and runtime identification.
3. Bring Horizon into the canonical build pipeline as a profile, retaining its current behavior.
4. Extract shared string tables/config schemas/theme helpers and eliminate duplicated implementations incrementally.
5. Consolidate build/package and test matrix.
6. Implement service protocol in both profile builds, then the desktop Service Tool.
7. Keep ROM recovery and the current flasher logic until OTA and hardware recovery tests pass.

## Risks to cover in regression tests

- rank/permission index mapping and group/POI enumeration;
- persisted theme index and invalid/legacy values;
- profile-specific labels and branding;
- theme rendering on 480x320 and RGB panels;
- MAX17048/panel power behavior where present;
- file-system mount failure must never auto-format user data;
- package compatibility and preservation of NVS/LittleFS on profile switch;
- firmware version/board identity and service-protocol version;
- reset/reconnect behavior across native USB re-enumeration.

## Stage 1 status

The initial source/configuration comparison is complete enough to define the merge boundary. A full function-by-function diff and baseline build/test run remain required before deleting or consolidating source modules. No production firmware logic has been changed in this audit commit.
