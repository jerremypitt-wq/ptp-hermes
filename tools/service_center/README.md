# Horizon Service Center — profile storage foundation

This is the first executable Service Center backend slice: portable profile validation, built-in profile discovery, custom-profile list/save/delete, and .hprofile import/export with optional SHA-256-verified assets.

- Profiles are independent of board and display diagonal.
- The fixed OS Settings section cannot be edited or removed.
- Profile assets are bundled below assets/.
- Imports write only to an explicit host directory and reject archive traversal, unexpected files, oversized content, and mismatched asset hashes.
- Custom profile saves use an atomic file replacement; deletion is restricted to direct JSON children of the selected custom-profile folder.
- This module never connects to a device, formats NVS/LittleFS, changes radio settings, or imports organizer signing keys / device grants.
- Firmware target selection remains a separate service.

Host test from repository root:

    python -m unittest tools.tests.test_service_center_profiles

This foundation enforces critical editor invariants, but is not yet a full JSON Schema draft 2020-12 validator or the Profile Designer UI.


## Device worker foundation (2026-12-07)

`device_service.py` provides the shared `DeviceWorker` and `QueueWriter` used by the firmware flasher and Map Studio. It standardizes thread lifecycle, output capture, exception reporting and the `log/stage/progress/done` event protocol. The application must keep one active worker at a time because stdout/stderr are redirected process-wide during a device operation.

The operation-specific transport functions are not yet unified: firmware uses the existing flasher/data-update pipeline and Map Studio uses `editor_data.upload_project`. The next task is to put port resolution and both transport adapters behind one Service Center device API.


## Shared serial/device operation checkpoint (2026-12-07)

- Firmware and Map Studio workers inherit DeviceWorker; stdout/stderr capture and log/stage/progress/done events are common.
- resolve_serial_port() is the common entry point for auto-detection and explicit COM selection.
- VID hints are passed through to esptool for both editor_data.upload_project() and the packaged data_update.update_device() path. This avoids dropping the reset-mode hint on native USB Serial/JTAG ESP32-S3 ports.
- Windows host/Tk and frozen GUI/CLI packaging passed on run 47883288678. Follow-up test run 47883584610 covers the final VID propagation change.
- The higher-level transport facade is still outstanding; current operations still delegate to their legacy modules. No physical PDA upload has been tested.


### 2026-12-07 — Validation update

- Windows run 47883584610 completed successfully: VID propagation regression, host/Tk tests, frozen GUI build and CLI smoke all passed at commit 5431b8184d9edd54cee6af010b621a0370ec3f47.
- Final GUI branding and map-project dialog cleanup is being checked on run 47884173161 at commit 79c4668c0147354fedf7e14fba11417a8a9c2f98.
- Firmware matrix run 47883941770 was cancelled before Panel 35/50 compilation completed. The last successful Panel 35/50 build remains 47874627931. A fresh non-cancelled matrix is still required; Panel 70 remains excluded.
- No physical PDA flashing, map upload or storage-preservation test is claimed.
