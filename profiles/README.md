# Horizon OS profiles

This directory contains data-only product profiles. Profiles configure one shared Horizon OS firmware; they are not separate firmware forks.

- `schema/horizon-profile-v1.schema.json` — JSON Schema contract, version 1.
- `examples/horizon-stalker.profile.json` — source-derived defaults from the previous Horizon firmware.
- `examples/hermes-field.profile.json` — source-derived defaults from the previous Hermes firmware.

Validate profiles from the repository root:

```powershell
py -3.13 tools\profile\validate_profile.py profiles\examples\horizon-stalker.profile.json profiles\examples\hermes-field.profile.json
```

The semantic validator uses only Python's standard library. The deployment/package builder will additionally verify the selected schema, profile/core compatibility, referenced asset files, asset hashes, and board compatibility.

## What profile data means

A profile holds defaults and editable templates. It is not the live player's device state. Callsign, character name, selected access profile/group, PINs, favorites, node identity, and per-device overrides remain in device-local state. Applying a profile update must not reset them. A deliberate "apply defaults" operation is separate.

The reserved Settings entry is owned by Horizon OS and never appears in `navigation.sections`. The seven configurable entries must each appear exactly once.

The profile compatibility fingerprint is generated at package time from the wire-code mappings, permissions, and POI semantics. It is not a user-editable value.

The board/diagonal is not encoded as a product profile. It is selected from a separate hardware manifest (CrowPanel Advance 3.5/5/7). A single profile can be deployed to any compatible board.

## Channel keys

`pskBase64` is optional and is only for a deliberately preconfigured channel. Treat profile files containing channel keys as secrets: do not publish them in a public repository or attach them to public issue reports. Normal profile examples intentionally contain no pre-shared keys.

## Schema evolution

A profile must declare its `schemaVersion`. Future incompatible profile changes require a new schema version and a migration tool. Do not silently reinterpret unknown permission IDs or grant rights because an old ID no longer exists.
