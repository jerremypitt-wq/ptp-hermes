# Offline Service Center Release — subsystem design

**Status:** Approved program scope; implementation plan submitted for review.  
**Parent:** `2026-12-08-horizon-parallel-program-design.md`.

## Intent

Deliver a single Windows EXE that can be copied to any supported PC, connected to a PDA over USB and used to install the appropriate Horizon OS build without internet, Python, PlatformIO or manually downloaded packages.

## Approaches considered

- Ship a thin EXE that downloads firmware/dependencies at runtime: rejected because it fails the field/offline requirement.
- Ship EXE plus separate ZIP/Python dependencies: workable for technicians, but increases setup mistakes and violates the one-file goal.
- Embed runtime, required libraries, GUI resources and validated 3.5/5 firmware packages in one PyInstaller EXE: selected.

## Design

- GitHub Actions builds firmware packages for 3.5 and 5 inches from the same commit used to package the EXE.
- Catalog manifest includes target panel, firmware version, file size and SHA-256. Missing, duplicate, malformed or mismatched packages fail closed.
- Frozen EXE includes Python, esptool, pyserial, Tk resources, profile library and both supported firmware ZIPs.
- App reads its resources from the frozen bundle and performs no runtime downloads.
- Clean Windows VM test disables networking before first launch and has no Python/Git/VS Code/PlatformIO installed.
- Physical USB tests on both supported panels are recorded separately from CI results.

## Constraints and non-goals

7-inch is excluded. No runtime internet. Do not label CI artifacts as hardware-tested. Normal flashing must preserve NVS/LittleFS and refuse partition mismatches before writing.

## Acceptance

The EXE launches from an isolated path with networking disabled, finds and verifies embedded firmware/profile resources, detects 3.5/5 panel identity, chooses the matching package, completes the normal service flow and reboots the PDA with user data preserved.
