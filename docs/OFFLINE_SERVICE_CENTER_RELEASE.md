> **Статус проверки:** этот документ фиксирует целевую архитектуру выпуска.
> Наличие one-file EXE и встроенного каталога не доказывает автономную работу
> на чистом Windows-ПК без сети. Такой сценарий требует отдельного теста
> с отключённым интернетом и подтверждения успешной прошивки физического ПДА.

# Offline Service Center and firmware distribution

Status: release architecture / current gap, 2026-12-07.

## User-facing release goal

The release must be a **single self-contained Windows executable**. After downloading it, the user connects a supported PDA over USB, chooses the installed Horizon OS release and target panel (3.5 or 5 inches), confirms the detected device, and flashes. The runtime installer must not invoke pip, PlatformIO, Git, a browser, external package managers or download firmware/dependencies. It must work offline after the EXE is downloaded.

## Build-time vs runtime dependencies

- Developer/CI firmware builds may resolve pinned toolchains and source dependencies. This is a build pipeline, not the user installation path.
- CI builds and audits Panel 35 and Panel 50 images, then creates validated flash ZIPs with manifest, exact addresses, partition map and filesystem image.
- The Windows release job embeds those validated ZIPs under `firmware_packages/` into the PyInstaller one-file Service Center. PyInstaller must collect esptool, serial libraries, LittleFS tools/runtime and all GUI assets.
- At runtime the EXE discovers its bundled catalog from `sys._MEIPASS/firmware_packages`, validates each package through the same safe ZIP/manifest verifier, and presents version + board + release channel. It may also permit a manually selected signed/verified offline package for recovery, but ordinary installation should not require external files.
- Package manifest includes firmware version, panel target, chip, flash mode/size, exact part offsets, SHA-256 for every image, source commit, Meshtastic dependency revision, profile/protocol compatibility and a CI-only/hardware-verified status. A panel mismatch is a hard stop, not a warning.
- No network code is used in the install/flash path. No code compiles firmware on the user's PC. No optional library is pip-installed at runtime.

## Safety and independence

- Firmware target is selected separately from game/profile data. Branding/theme/rank/group labels are presentation/configuration and cannot fork the radio protocol.
- Normal firmware update preserves NVS/LittleFS and player data. Full chip erase, partition rewrite and filesystem format are recovery/clean-install actions with separate explicit confirmation.
- The release executable can offer several firmware versions; profiles and map packages remain separately versioned payloads. Updating firmware does not silently apply a profile or alter group/rank labels.
- Service Center's GUI must be able to identify, flash, diagnose and recover without a Python installation. ROM/esptool recovery remains included.
- 7-inch builds are intentionally excluded from current release catalog until supported hardware and validation are available.

## Current implementation gap

Current CI generates per-panel ZIP artifacts and the Service Center is packaged as a PyInstaller one-file EXE with its Python dependencies bundled. The GUI still selects a firmware ZIP from a file picker, and the current Windows workflow does not yet embed a version catalog into the EXE. Therefore the release does **not yet** meet the final "download one EXE, no other files" goal. Do not describe it as complete until a release workflow embeds both panel packages, offline catalog selection works, and a clean Windows VM with network disabled completes the flash-package validation and GUI smoke tests (actual hardware flashing still requires a device test).
