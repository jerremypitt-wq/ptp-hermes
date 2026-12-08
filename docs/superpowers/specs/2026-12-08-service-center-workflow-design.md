# Unified Service Center Workflow — subsystem design

**Status:** Approved program scope; implementation plan submitted for review.  
**Parent:** `2026-12-08-horizon-parallel-program-design.md`.

## Intent

Make pre-game preparation fast and predictable: connect a PDA, identify it, edit or select a game profile, inspect the summary, apply the profile or install the OS, and verify the result in one desktop application.

## Approaches considered

- Keep current separate navigation and editor launch paths: least code change, but retains the fragmented flow and duplicated UI state.
- Build a new desktop application from scratch: allows a clean design, but discards working flasher, map formats, profile store and DeviceWorker.
- Evolve the current Tk application shell and embed all workspaces: selected; reuse existing tested operations and remove detached editor windows.

## Design

- One Tk root and one application window.
- Profile Designer and Map Studio remain embedded pages/workspaces in the same shell.
- Firmware page does not expose internal ZIP selection in normal operation. It identifies the board, selects a compatible embedded package and presents a concise install summary.
- Primary action is one clear install/apply action. Advanced recovery is separate and explicit.
- Device operations use the existing background worker/event queue and HZSC/2 transport.
- Profile preview is driven by the same profile IDs, component descriptors and semantic theme tokens as firmware. Preview target (3.5 portrait/landscape, 5-inch, 7-inch) is editor state only.
- Hardware-only behaviors are labeled as not emulated; the preview does not pretend to simulate radio or peripherals.

## Constraints and non-goals

No new window for Profile Designer or Map Studio. Do not discard existing map project formats or proven map workflows. No user-facing internal package list. Do not block Tk UI on serial or file operations.

## Acceptance

GUI smoke proves one root/window, editors stay embedded, the preview follows the shared firmware/profile contract, and the install flow shows the detected board and compatibility summary before the operator confirms.
