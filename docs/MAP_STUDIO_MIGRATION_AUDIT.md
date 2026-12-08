# Map Studio migration audit

**Status (2026-12-08):** source audit, canonical archive importer/format v3, georeference editing UI, and single-app Service Center integration (M1–M4) are implemented. Host tests passed at earlier checkpoints; latest packaging and simulated radio/map CI must be checked against the current branch head. Hardware map upload is not claimed.  
**Date:** 2026-12-07  
**Canonical repository:** `jerremypitt-wq/ptp-hermes`  
**Scope:** existing Horizon Map Studio versus the current Hermes map editor/data model. This document records source inspection; it does not claim that the Horizon UI has already been ported.

## Executive result

The Horizon Map Studio must not be copied wholesale into Hermes. The two projects share the same base single-map `MapProject` implementation, but their multi-map models and `.hzmap` archive layouts have diverged. Both use the numeric format version `2`, but that version number does **not** identify a compatible archive format.

The current Hermes branch already has a newer multi-map model with stable point IDs, a persistent set of used map IDs, a preview flag per tab, and panel preview metadata. Horizon adds WGS84 georeference anchors and its own multi-map upload implementation. A direct replacement of Hermes `editor_data.py` or `map_editor.py` with Horizon files would regress or discard existing Hermes project semantics.

Recommended direction: keep the Hermes data model as canonical; add a backward-compatible Horizon archive importer and migrate georeference anchors into an optional, editor-only field in the canonical model. Port the georeference workflow as a focused feature into the current editor, not by replacing the editor foundation.

## Verified source comparison

| Area | Hermes integration branch | Horizon source | Migration decision |
|---|---|---|---|
| Single-map project | `MapProject`, archive contains `map.jpg` + `points.json`, format 1 | Same implementation and layout | Reuse as-is; maintain regression fixtures |
| Multi-map model | `MapSetProject` in `editor_data.py` | `MultiMapProject` in `multi_map.py` | Keep Hermes model; write explicit importer |
| Multi-map archive | `project.json` + `maps/<id>.jpg`; format 2 | `project.json` + `map<id>.jpg`; format 2 | Detect by archive member names and manifest schema, not version number |
| Point identity | Stable numeric point IDs, next-ID counter; IDs survive tab reordering and are not recycled | Point records do not carry the same stable IDs; tab-local IDs are generated for deployment | Preserve Hermes stable IDs; derive legacy import mapping deterministically without overwriting existing IDs |
| Map identity | Used-tab-ID history retained after tab removal | Next tab ID retained; removed tab IDs are not tracked as a historical set | Preserve Hermes used-ID history |
| Preview metadata | Per-tab preview flag; selected panel preview value stored in project | No equivalent per-tab preview field in the legacy multi-map manifest | Keep Hermes preview behavior |
| Georeference | Not present in current Hermes project model | Up to 20 anchors per map, WGS84 lat/lon plus pixel X/Y; editor-only | Add as optional project metadata; never package anchors for PDA upload |
| Upload | Hermes uses its current `editor_data`/flasher pipeline | Horizon `multi_map.upload_project` patches LittleFS map files and handles removed map tabs | Reuse canonical Hermes uploader; audit preservation behavior separately before changing it |
| UI | `MapEditor(tk.Toplevel)` with current Hermes tabs, stable point IDs, export and upload | `MapStudio(MapEditor)` subclass adds georeference panel, tab ordering, upload console and Horizon-specific controls | Port feature-level UI; do not transplant subclass unchanged |
| Desktop shell | Hermes has `flasher_gui.App(tk.Tk)` and a separate `EditorApp(tk.Tk)` | Horizon Map Studio starts its own root/window and uses `map_studio_console.ProjectConsole` | Integrate into one Service Center root; use child frames/windows, never create a second Tk root |

## Critical compatibility findings

1. **The `.hzmap` extension is ambiguous.** Both multi-map formats declare format number 2, but Hermes stores images under `maps/<id>.jpg` and uses a manifest with `panel`, `next_point_id`, `used_tab_ids`, per-tab `preview`, and stable point IDs. Horizon stores images as `map<id>.jpg` and its manifest has `next_id`, tabs and optional `anchors`. A version-only dispatch would misread one format as the other.
2. **The shared single-map archive is a compatibility bridge.** Both implementations load the original `map.jpg` + `points.json` format. This can be used as the lowest-risk common interchange format, but it does not carry multi-map IDs, preview settings or georeference anchors.
3. **Georeference data is authoring metadata, not device map data.** Horizon explicitly keeps WGS84 anchors inside the desktop project and excludes them from PDA upload. The unified project must retain this rule.
4. **Point identity must not regress.** The Hermes model deliberately preserves stable point IDs and historical map IDs. Any importer or editor refactor must not silently renumber existing Hermes projects.
5. **Uploader replacement is unsafe without separate tests.** Horizon's uploader has explicit filesystem patching and removed-tab cleanup logic. The unified application should call one canonical uploader only after parity tests cover existing map files, user POIs, received POIs, removed tabs, backup and LittleFS mount-without-format behavior.

## Proposed canonical project format

- Keep `MapProject` as the shared image/point primitive.
- Keep `MapSetProject` as the canonical multi-map data model and its current Hermes identity semantics.
- Add an optional `anchors` mapping keyed by stable tab ID. Each anchor has a bounded name, pixel coordinates within the source image, and finite WGS84 latitude/longitude.
- Anchor validation must retain Horizon's limits: at most 20 per tab, unique pixel and geographic coordinates, X/Y inside the source image, latitude in [-90, 90], longitude in [-180, 180].
- Increment the canonical archive format version when the manifest is extended. Do not reuse version 2 for a changed schema.
- The importer should identify archive type by exact member set and manifest shape:
  - original single-map archive;
  - Horizon multi-map archive (legacy format 2);
  - Hermes multi-map archive (current format 2).
- Legacy Horizon imports should preserve tab IDs, names, point data and anchors. Stable point IDs should be assigned once in deterministic archive/tab/point order and saved in the canonical format. The original source archive must never be modified.
- Export always writes the canonical Hermes format. An optional legacy export can be considered later, but it must be explicit and tested.
- PDA upload packages must not contain georeference anchors or desktop-only project metadata.

## Integration stages and acceptance criteria

### Map Stage M1 — Audit and format fixtures (completed)
- Compare source models, archive layouts, editor inheritance, georeference behavior and upload paths.
- Record format collision and migration hazards.
- **Evidence:** this audit; source files inspected in both repositories.
- **Exit:** a documented compatibility plan exists; no source files replaced.

### Map Stage M2 — Canonical model and legacy import (in progress)
- [x] Add explicit archive detection and a Horizon multi-map importer.
- [x] Add optional anchors to Hermes `MapSetProject` and canonical archive format v3.
- [x] Keep old Hermes single-map and multi-map projects readable in the loader.
- [x] Add fixtures for Horizon legacy multi-map and Hermes v2 migration, including anchor round-trip.
- [x] Run host tests and fix any migration regressions (Windows workflow host test step passed on commit `1ff3179281d457452b8db25527e0534904782a43`).
- [x] Confirm desktop-only anchors are excluded from PDA package output in the migration test.
- [ ] Add further malformed-anchor/archive tests.
- **Exit:** Horizon project can be imported, saved canonically and reopened with all map/point/anchor data intact; all migration tests pass.

### Map Stage M3 — Unified editor features (completed)
- [x] Add a georeference mode to the current Hermes editor without replacing its tab, preview, stable-ID or point-editing model.
- [x] Keep anchors visible/editable in the desktop project only; uploader continues to generate only firmware-supported map/POI files.
- [x] Extend the real Tk GUI smoke test to create an anchor, save/reopen it and assert the anchor is absent from the PDA package.
- [x] Windows host regression and real-Tk smoke tests passed on commit `12676b63d8ae4614d2ff85316567b1852652c366`.
- **Exit:** GUI smoke test covers map tabs, point editing, georeference CRUD, save/reopen and upload isolation.

### Map Stage M4 — Service Center integration (in progress)
- [x] Add Map Studio launch to the Service Center main window as a child window in the same process.
- [x] Reuse the main window's COM-port and baud selection, progress bar and log; remove the separate Map Studio GUI executable from the product build.
- [x] Add a background map-upload worker and block concurrent firmware/map writes.
- [x] Protect unsaved map edits when the main Service Center window is closed.
- [x] Build and frozen self-test the one-GUI-executable package on commit `03320d6c184a1866be758d4d69e97819dfc6e0ae`.
- [x] Consolidate stdout/stderr capture, thread lifecycle, exception reporting and GUI completion events into shared `DeviceWorker`/`QueueWriter` in `tools/service_center/device_service.py`.
- [ ] Unify serial-port resolution and the actual firmware/map transport adapters behind the same device-service API; operation-specific `go()` methods still call their existing transport modules.
- [x] Re-run the final Windows package after the unsaved-close guard and log formatting fix: host/Tk tests, one-file builds, frozen GUI self-test and CLI smoke all passed on commit `3e25b4c20b0489890797867327f8e723994406bf`.
- **Exit:** one desktop application opens Map Studio, uses one unified device/port/transport service, and has verified packaged deployment behavior.

### Map Stage M5 — Upload parity and regression
- Verify LittleFS is mounted without formatting.
- Verify only intended map files are changed; backup is created and restored on failure.
- Verify user and received POIs are preserved or removed only according to explicit map-tab deletion semantics.
- Verify georeference anchors never reach PDA storage.
- **Exit:** automated host tests and 3.5/5 build matrix pass; hardware upload remains separately labelled as not tested until exercised on devices.

## Known limitations / not yet claimed

- This audit does not prove that the current uploader is safe in every power-loss/failure scenario.
- The georeference UI is integrated into the embedded Map Studio editor; it remains editor-only metadata.
- The Horizon legacy archive importer and canonical format extension are implemented and covered by host migration tests.
- No actual PDA upload or hardware test has been performed as part of this audit.
- This work does not include 7-inch firmware builds; that target remains deferred by product decision.


## Implementation checkpoint — 2026-12-07

- Commit `7799cdf714095dee415488a6e15e84bf1b97627d`: `MapSetProject` now writes canonical `.hzmap` format 3, carries optional per-tab WGS84 anchors, and reads Horizon legacy format-2 archives by archive layout/manifest shape rather than the colliding numeric format value.
- Commit `1ff3179281d457452b8db25527e0534904782a43`: added migration tests for Horizon legacy multi-map import with georeference round-trip and Hermes format-2 stable-ID compatibility.
- The legacy importer deterministically assigns point IDs because Horizon's old archive did not persist the Hermes stable point IDs. It reserves all map IDs below Horizon's `next_id` to avoid reusing removed IDs.
- These changes are committed but **not yet marked verified**; the Windows host regression workflow for the newest code must complete successfully.


**Verification update (2026-12-07):** Windows workflow run [47877413591](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/47877413591) completed the host test step successfully, including project ZIP, LittleFS update, editor and new migration tests. Packaging/smoke-test steps were still running at the time of this update. Radio-boundary host tests passed on commit `cbafbc1e4ff6719e4c34123f8da114d6b43831f3`; the simulated adapter/map job was still running. This verifies host behavior only, not hardware uploads.


### 2026-12-07 — Map Stage M3 code checkpoint

- Commit `30b5b7d4fad4e70948ccea2e4fd952b8d600331f`: added WGS84 georeference editing mode to the existing Hermes map editor. The map canvas displays anchors; the side panel supports add/edit/delete; map-tab switching resets selection safely.
- Commit `861a72c2740b1bab0a50c7d980f2f3c3b8cba0bc`: extended the real Tk smoke test to create an anchor, persist/reopen it and verify it is not present in the exported PDA data package.
- **Historical verification note:** the Windows workflow for that GUI checkpoint was running when this entry was first written. Later M4 validation is recorded below. No physical PDA upload is claimed.


### 2026-12-07 — Map Stage M4: single-app integration

- The official GUI is now named **Сервисный Центр Горизонт** and opens Map Studio as a child window in the same process. It is no longer packaged as a separate Map Studio executable.
- Map Studio reuses the main COM-port/baud controls and the main progress/log queue. Map upload runs in a background worker; concurrent writes are blocked.
- The main application now prompts before closing if Map Studio has unsaved changes.
- `build_exe.bat` now produces `HorizonServiceCenter.exe` and the optional console recovery utility `HorizonServiceCenter-CLI.exe`. The legacy `map_editor_app.py` remains only as a developer entrypoint and is not included in the product package.
- Windows host tests, real Tk widget tests and frozen EXE self-test passed on commit `03320d6c184a1866be758d4d69e97819dfc6e0ae`; the unsaved-close guard host/Tk tests passed on `12676b63d8ae4614d2ff85316567b1852652c366`. A further Windows run for the final log-format fix is pending.
- Firmware build matrix: Panel 35 and Panel 50 both passed on workflow run [47874627931](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/47874627931). The 7-inch target remains excluded. These are CI builds, not hardware tests.


### 2026-12-07 — Shared device worker foundation

- Added `tools/service_center/device_service.py` with common `DeviceWorker` and `QueueWriter`.
- Both `FlashWorker` and `MapUploadWorker` now inherit the same worker lifecycle, stdout/stderr bridge, exception logging, completion event and queue protocol. Completion is queued only after stdout/stderr are restored, preventing the UI from starting a second write while the previous worker still owns the global stream redirect.
- The Service Center keeps a single active worker and shares the selected COM port/baud and GUI log/progress.
- Windows host tests and real Tk tests passed; the frozen GUI and CLI were built and smoke-tested successfully on commit `3e25b4c20b0489890797867327f8e723994406bf`.
- **Still outstanding:** consolidate port resolution and transport calls into one higher-level service API. Current firmware and map operations still invoke their respective existing flasher/data-update and editor upload functions.


### 2026-12-07 — M4 shared operation infrastructure

- FlashWorker and MapUploadWorker now use the same DeviceWorker lifecycle and QueueWriter event bridge.
- Firmware and map operations use the same serial-port resolver, including auto-detection and VID extraction from an explicitly selected COMx [VID:PID] entry.
- The USB VID is now carried through direct map upload and the packaged map-data update path into flasher.global_argv. This preserves the existing ESP32-S3 USB Serial/JTAG reset-mode selection rather than rediscovering the port later and potentially choosing the wrong reset sequence.
- Host/Tk tests and the frozen GUI/CLI package passed on run 47883288678 at commit e3d066b891a73d18cae7c20b9755c453fd227c31. The follow-up run for the VID-path regression assertion and final GUI metadata is pending: 47883584610.
- The actual operation adapters are not yet fully moved into the shared service layer; firmware flashing still uses flasher/data_update, and map upload uses editor_data.
- No physical PDA flashing or map upload was performed.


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
