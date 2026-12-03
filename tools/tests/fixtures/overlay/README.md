# Pinned Meshtastic source fixtures

These are unmodified files from [Meshtastic firmware v2.8.1, commit
`8e6a88d06f44cad26f1e8d7cd402939ccacb9b4c`](https://github.com/meshtastic/firmware/tree/8e6a88d06f44cad26f1e8d7cd402939ccacb9b4c),
used so the overlay's actual command-line tests work offline. `NodeDB.cpp.gz`
contains the complete `src/mesh/NodeDB.cpp` (gzip, no stored timestamp), not a
mock or a fragment. `FSCommon.{h,cpp}`, `SafeFile.{h,cpp}` and
`mesh/mesh-pb-constants.cpp` are the actual implementations relevant to the
patch. The upstream project is GPL-3.0. SHA-256 of the uncompressed LF files:

- NodeDB.cpp: `82c1491c1542fb96e28a653b1e8e381f44996ff67d5c2256d3564bf990f9534c`
- FSCommon.h: `cdbe60c178bb075127ed2c2c0f77a5350591fe2c34119fd1711136a856b6a042`
- FSCommon.cpp: `6fd90535f73f3bc159efc4ab17b3a6bfe94cb00df2e74dbc5c5dc139300aed81`
- SafeFile.cpp: `f192b2afda5d845726b1ee25ca1c9c3a48f0b48bffbda57d7305a823a6574270`
- SafeFile.h: `8b45416ad8057c2f4a3b27771a3662a33c8efb8dff9b71b7bd3c328842a64560`
- mesh-pb-constants.cpp: `f73653753fd8099542dd0df0c6317368f2d7a079cdaf3e7c124dcf667efe69a2`

Tests validate the hashes and the exact patch, exercise failure paths with host
doubles, and verify the manual-reset function remains unchanged. They do not
compile the full upstream firmware, emulate an ESP32, or validate real flash.
