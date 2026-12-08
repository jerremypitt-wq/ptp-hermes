# Horizon OS — approved parallel development design

**Date:** 2026-12-08  
**Status:** Approved by the project owner in conversation; implementation plans are submitted for review.  
**Base:** `horizon-os` at `ec58d7f3822b5f00fc831a3976e07255e025fd21`.

## Intent

Turn Horizon Service Center and Horizon OS into a practical, repeatable preparation and servicing workflow for field-game devices. The organizer should prepare one game profile, connect devices over USB, identify and check them, apply the profile or install the selected OS build, and confirm the result without internet access or a phone.

The immediate work is split into independently testable tracks so protocol, profile runtime, desktop UX and offline release can progress without waiting for one another.

## Approved approaches

- **A — Service Center first:** improves the operator workflow quickly, but leaves profile application and device communication dependent on incomplete service interfaces.
- **B — protocol/security first:** creates a stronger device foundation, but delays the visible preparation workflow and overbuilds the game permission model.
- **C — parallel tracks with shared contracts (selected):** develop the USB service protocol, profile/runtime model, desktop workflow and offline release independently, integrating at explicit contract checkpoints.

## Product decisions

### Game ranks and permissions — simplified model

The product does **not** require organizer-signed grants, per-player permission objects, cryptographic role proof, grant expiry, revocation infrastructure or a new authorization layer over Meshtastic.

The intended model is the existing simple rank system:

1. The game profile contains a catalog of ranks.
2. The profile configures the permission set for each rank.
3. During the game, a participant's rank is selected directly in that participant's on-device dossier.
4. The device uses the selected rank and the profile's rank-permission mapping for the existing game actions.
5. The visible rank label and its configured permission set are profile data; there is no separate organizer credential workflow.

Keep ordinary input validation, stable rank IDs, bounds checks and existing ownership rules. Do not treat this as cryptographic authorization, and do not add signatures or new PKI requirements. Preserve the existing practical behavior of the rank system. The four built-in ranks and their current permission semantics remain the baseline; custom rank entries already supported by profiles must not be silently discarded.

The current roadmap's organizer-signed-grant item is superseded by this decision. Older audit documents remain historical records, not implementation requirements.

### Device and firmware

- One Horizon OS source tree; Hermes and Horizon are editable, exportable built-in profiles.
- Build and verify 3.5-inch and 5-inch targets. Keep 7-inch deferred until hardware is available.
- Preserve Meshtastic PKI, packet routing and the working radio stack. No HzMesh production rewrite.
- Firmware build/board target and game profile remain separate concepts.
- Profile edits must not require reflashing the OS.
- Ordinary profile application and firmware updates must preserve NVS, LittleFS, chat history, maps and other user data. No implicit erase or filesystem format.
- Profile application must be staged, validated, committed atomically where the storage model permits, and have a recoverable failure path.

### Service Center

- One desktop application window. Profile Designer and Map Studio are integrated workspaces, not separate editor windows.
- Profile preview must follow actual firmware screen geometry and shared profile/component semantics, not an unrelated mock.
- The firmware workflow is: select/edit profile → open firmware/service page → see device identity and a concise operation summary → press one install/apply action → see progress and verified result.
- Do not ask the operator to select internal firmware packages in the normal flow. Choose the compatible embedded package from the detected board; only ask for board selection when the device cannot identify itself.
- Ship a self-contained Windows EXE containing required runtime dependencies and supported 3.5/5 firmware packages. No runtime download or internet dependency.

## Parallel workstreams

1. **USB Service Protocol:** complete the host/firmware HZSC/2 contract, device identification, status/diagnostics and transactional profile transfer. HZSC/2 must not be sent until firmware and host both negotiate it.
2. **Profile Runtime and Game Ranks:** make the existing portable profile format operational on-device; apply rank catalog and per-rank permissions; let the participant select a rank in the dossier; preserve existing permission semantics without signed grants.
3. **Unified Service Center UX:** one-window workflow, integrated editors, faithful profile preview, device summary and one-action deployment.
4. **Offline Release and Acceptance:** reproducible 3.5/5 packages inside the one-file EXE, offline dependency closure, CI verification and a clean Windows offline acceptance procedure.

## Shared integration checkpoints

- Freeze the HZSC/2 frame and command contract, then implement the matching firmware endpoint.
- Freeze the profile schema/runtime contract, including rank IDs and permission mapping.
- Integrate the host transport and profile application only after both sides agree on message schemas and transaction semantics.
- Verify that profile application does not modify firmware partitions, NVS or unrelated LittleFS files.
- Integrate release packaging only from the same commit that passed the 3.5/5 firmware and host tests.

## Global acceptance

- Both active firmware targets build: 3.5 and 5 inches.
- Host and firmware agree on HZSC/2 framing, command IDs, response codes, timeouts and payload limits.
- Service Center identifies the device, displays useful diagnostics, applies a validated profile and reports the actual result.
- Rank catalog and rights are driven by the selected profile; the participant can choose their rank in the dossier. No organizer signature workflow exists.
- A failed profile apply leaves the previous active profile usable and does not erase user data.
- The Windows EXE starts and completes the normal workflow on a clean Windows machine with networking disabled.
- Physical USB tests on both target panels remain a separate required acceptance gate; CI is not hardware certification.

## Explicit non-goals

- Organizer-signed grants or cryptographic proof of a player's rank.
- Per-participant permission issuance or management.
- New radio stack or replacement of Meshtastic.
- 7-inch production build before test hardware exists.
- Implicit NVS/LittleFS formatting or data erasure.
- Reintroducing separate editor windows or manual internal package selection.
