# Horizon OS / Horizon Service Center — migration audit

**Audit date:** 2026-12-07  
**Horizon source baseline:** `jerremypitt-wq/pda-horizon@5cd3fcbba45924c12eabe6c2f344db992b60a2ff`  
**Hermes integration baseline:** current `fix/35-portrait-menu-channels` branch  
**Status:** preliminary file-level inventory and reuse classification; not a completed semantic/line-by-line merge audit.

## 1. Executive findings

The repositories are structurally similar but are not interchangeable copies. Both contain an ESP32-S3 Meshtastic-derived firmware, a desktop flasher, map/data tooling, build scripts and tests. The Hermes tree currently has a broader board/runtime and transport/safety layer; the Horizon tree contains a distinct Map Studio and multi-map workflow that must not be discarded during consolidation.

The safe direction remains:

- one Horizon OS firmware source tree;
- Hermes and Horizon as built-in editable profile data, not separate firmware forks;
- one Horizon Service Center desktop application;
- board target selected independently from the active profile;
- preserve existing map authoring, data update, firmware safety and field flashing behavior while consolidating.

No source directory has been copied wholesale. The existing implementations must be merged by responsibility, with tests retained and extended.

## 2. Firmware source inventory

### Horizon tree

- Firmware application: `src/horizon/`
- Board manifest: `boards/elecrow-adv-35.json`
- Board variant: `variants/elecrow-adv-35/`
- Build tooling: `tools/build/`
- Tests: `tools/tests/`

The Horizon application has dedicated battery, chat, contacts, display, map, map UI, setup, sound, storage, theme, tools, UI and view modules. Its current checked-in board inventory is 3.5-inch only.

### Hermes integration tree

- Firmware application: `src/germes/`
- Board manifest: `boards/elecrow-adv-s3.json`
- Board variants: `variants/elecrow-adv-35/`, `variants/elecrow-adv-50/`, `variants/elecrow-adv-70/`
- Build tooling: `tools/build/`
- Tests: `tools/tests/`

Hermes includes additional board abstraction and peripherals, Meshtastic radio adapters, storage fault handling, RTC/fuel gauge support, display/backlight/STC control, node database guards, and experimental HzMesh/RX components. Those experimental components are not automatically part of the production Horizon OS scope.

The current active firmware build/test matrix is 3.5-inch and 5-inch. 7-inch remains dormant until hardware is available; its existence in source/variant directories is not release support.

## 3. Desktop tools inventory

### Common concepts, divergent implementations

The following modules exist in both repositories but differ substantially in size and responsibilities:

| Module | Horizon | Hermes | Migration direction |
|---|---|---|---|
| `flasher.py` | basic package loading and esptool workflow | expanded package validation, partition-table checks, image checks, reset-mode selection and write preflight | use Hermes safety path as baseline; port only missing Horizon requirements after tests |
| `flasher_gui.py` | Tkinter flasher UI | expanded Tkinter UI with port VID/reset handling and map-data flow | consolidate into one application shell; keep worker/backend API stable |
| `data_update.py` | map package validation, mount, patch and update | additional map/tab parsing, capacity checks, selected-map preservation and ZIP export | combine formats and keep the stronger preservation/capacity validation |
| `editor_data.py` | single-map project and upload | single-map, tab and map-set project models plus export | retain compatible formats; add schema/version migration rather than breaking existing projects |
| `map_editor.py` | map editor widget | expanded map editor widget | merge by feature and regression tests, not by file replacement |
| `make_package.py` | firmware package generation | similar package generation with extra safety/metadata handling | one package contract and one validator shared by build and Service Center |

A simple line-count comparison is not sufficient to choose a winner: the same filenames conceal different behavior and different file-format expectations.

### Horizon-only authoring capabilities

Horizon contains:

- `tools/flasher/map_studio.py`
- `tools/flasher/map_studio_console.py`
- `tools/flasher/multi_map.py`
- `tools/flasher/README-MAP-STUDIO.md`

These provide the more advanced Map Studio / multi-map authoring workflow. They are product functionality and must be preserved in the unified Service Center. Hermes currently has tab/map-set project support and stronger data-update safety checks, but does not contain a direct equivalent of Horizon's Map Studio module set.

### Hermes-only service and safety capabilities

Hermes currently contains:

- stronger firmware manifest and partition-layout validation in `flasher.py`;
- USB VID-aware reset selection for ESP32-S3 native USB versus USB-UART bridges;
- selected-map preservation and filesystem-capacity checks in `data_update.py`;
- more extensive build/package regression tests;
- a separate CLI and Windows build workflow for the field flasher.

These are essential for the Service Center device maintenance and recovery functions. Do not regress them while integrating Map Studio.

## 4. Recommended Service Center architecture

Use one desktop application with distinct workspaces backed by shared services:

1. **Device & Firmware** — package validation, board selection, USB discovery, diagnostics, flashing, update and recovery.
2. **Profile Designer** — profile import/export, editable navigation, themes, dossier presets, permissions and boot branding. Fixed OS Settings remains reserved.
3. **Map Studio** — reuse Horizon Map Studio and multi-map models, integrated with Hermes map/data validation and safe deployment.
4. **Network Setup** — initial network defaults only; channels remain editable on-device. Do not expose hardware limitations in the profile editor.
5. **Organizer & Game Rights** — game key management, device fingerprints, signed grants, revocation and audit history.
6. **Diagnostics** — common device protocol, logs, storage/partition state, battery/radio metrics and support bundle export.

The UI should not directly own esptool calls, map filesystem mutation or profile serialization. Keep those in testable service modules. Firmware flashing, map deployment and profile deployment need separate preflight and preservation policies.

## 5. Migration order and acceptance criteria

### A. Freeze contracts before UI consolidation

- Define a shared firmware package manifest and board ID contract.
- Define portable profile schema and migration rules.
- Define Map Studio project/package versioning and backward compatibility.
- Define the device USB service protocol and capability negotiation.
- Keep profile identity independent of board/diagonal.

### B. Extract backend services

- Move the Hermes flasher validation/update logic behind a stable backend interface.
- Port Horizon Map Studio and multi-map project models as a separate backend service.
- Consolidate duplicate map package validation and filesystem update logic.
- Add host tests for import/export, capacity checks, interrupted update and preservation of unselected maps.

### C. Build one desktop shell

- Reuse the current Windows packaging and field-flasher distribution workflow as the first delivery path.
- Integrate Device & Firmware, Map Studio and Profile Designer into one app.
- Keep a standalone recovery CLI available even when the main UI is unavailable.
- Do not require PlatformIO or internet access on the field laptop for normal device service.

### D. Verify firmware convergence

- Perform a function-by-function comparison of `HorizonView`, `GermesView`, UI, map, contacts, storage, battery, time and security behavior.
- Classify each implementation as shared, profile data, board-specific or experimental.
- Merge only after tests capture behavior that must remain.
- Build active targets 3.5-inch and 5-inch; do not build 7-inch until hardware is available.

## 6. Explicit non-goals for this stage

- No wholesale copy of `src/horizon` over `src/germes` or vice versa.
- No deletion of Horizon Map Studio or multi-map project support.
- No conversion of the current experimental HzMesh modules into the production radio path without a separate acceptance decision.
- No profile-to-diagonal binding.
- No formatting NVS/LittleFS during profile changes or ordinary firmware updates.
- No claim of hardware validation from host tests or GitHub Actions.

## 7. Current implementation status

- Profile schema and built-in Hermes/Horizon profile bundles exist in the integration repository.
- Product architecture and Service Center roadmap exist.
- Transport identity bridge now carries a verified Meshtastic XEdDSA identity from the synchronous packet callback into the text event; this is only transport identity, not yet a signed organizer grant.
- Current 3.5-inch and 5-inch build matrix is configured in CI.
- The Service Center itself is not yet a unified desktop application. Existing flasher and map tools remain separate executables until the backend and workspace migration is completed.
