# Profile Runtime and Game Ranks — subsystem design

**Status:** Approved program scope; implementation plan submitted for review.  
**Parent:** `2026-12-08-horizon-parallel-program-design.md`.

## Intent

Make the existing portable `.hprofile` format the actual source of game configuration on the PDA. Rank configuration must remain simple for organizers and participants.

## Approaches considered

- Keep profile editing desktop-only and leave firmware hard-coded: least change, but edited profiles cannot control devices.
- Add a cryptographic organizer grant system: provides stronger identity guarantees, but creates the per-player issuance, signing, expiry, revocation and support workflow the project does not need.
- Load rank catalog and per-rank permissions from the game profile, and let each participant choose their rank in the on-device dossier: selected. This matches the former working gameplay model and keeps setup quick.

## Design

- Profile carries rank options with stable IDs and a permission set for each rank.
- Built-in Hermes/Horizon rank ladder and current rights are preserved. Custom ranks already supported by the profile editor remain usable on device.
- Participant chooses their rank in the existing dossier editor. The selected rank ID is announced and stored using the existing Dossier2 format.
- Permission checks for announcements and map actions use one shared lookup from active profile rank ID to capability bits.
- Keep own-object edit/delete rules separate from rights to edit/delete other participants' objects.
- Unknown rank IDs are preserved and displayed neutrally; they must not accidentally inherit the first rank's permissions.
- No organizer signatures, grant objects, per-player ACLs, new public keys or extra PKI layer.

## Constraints and non-goals

Do not change Meshtastic transport or packet routing. Do not format storage or clear dossier/contact/chat/map data during profile activation. Preserve the existing Master-PIN local edit gate unless a separate product decision changes it. The selected rank is game metadata, not cryptographic proof.

## Acceptance

A profile can be validated, stored and activated; every configured rank displays correctly; a participant can select a rank in the dossier; Dossier2 carries the stable ID; and firmware action handlers consistently enforce the matching configured permission bits.
