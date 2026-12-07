# Horizon OS board manifests

Board manifests are separate from product profiles. One product profile can run on multiple board manifests; a board manifest defines the physical target, memory, display/touch/radio buses, partition assumptions, PlatformIO mapping, and safe identification policy.

The first manifest is the source-audited **CrowPanel Advance 3.5″ ESP32-S3** target:
`manifests/elecrow-crowpanel-advance-s3-35.board.json`.

Validate from the repository root:

```powershell
py -3.13 tools\boards\validate_board.py boards\manifests\elecrow-crowpanel-advance-s3-35.board.json
```

Important rules:
- Device-reported board ID from the running Horizon OS service protocol is authoritative.
- USB VID/PID is only a discovery hint. It does not distinguish the display diagonal.
- In ROM recovery mode, the application cannot identify the display; the operator must choose and confirm the exact hardware target.
- The manifest's `flashEnabled` remains false until the integrated firmware build and the physical hardware target have both been validated.
- An `otaStatus` of `not-verified` blocks assumptions about safe OTA. The installed partition table must be read back and checked before OTA is enabled.

## Hardware generations

The current Hermes source tree includes the older ESP32-S3 3.5″, 5″ and 7″ targets. The 5″ S3 source has multiple radio-slot pinout variants (including NSS on GPIO8 versus GPIO2) depending on board revision. The 7″ S3 target is an 800×480 RGB design.

Newer CrowPanel Advance ESP32-P4 5″/7″ models are different hardware: they use a different SoC and display interfaces (including 1024×600 MIPI-DSI on the newer 7″ model). They must never reuse the older ESP32-S3 manifest or binary simply because the display diagonal matches.

The 5″/7″ manifests will be added only after the hardware generation and radio-module/panel revision are specified. The 3.5″ S3 target is the first unified integration target.
