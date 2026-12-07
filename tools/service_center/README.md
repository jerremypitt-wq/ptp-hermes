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
