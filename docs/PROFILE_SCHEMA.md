# Horizon OS portable profile format (v1)

The initial JSON Schema and the two built-in profile files live under `profiles/`. A profile describes user/game configuration, not firmware or hardware.

## Portability rules

- No diagonal, display orientation, board ID, pin map, partition table, firmware binary, or hardware restriction is stored as a profile requirement.
- Service Center preview selection (3.5-inch portrait/landscape, 5-inch, 7-inch) is editor state, not exported profile content.
- Firmware/board target is selected independently during build and flashing.
- `os.settings` is a fixed OS-owned section. It is not present in the editable `homeSections` array; the schema reserves its fixed ID and label.

## Contents

- `ui.homeSections`: stable section IDs and profile-visible labels/order. IDs are not derived from labels.
- `themes`: editable semantic color palettes. The Hermes baseline retains the two original palette families (Matrix/Hermes) for each of its five color choices; Horizon retains its seven palettes.
- `dossier`: callsign/name defaults, 1–64 rank options, 1–15 group options, and access profiles keyed by stable `legacyIndex` (0–255). Dossier option IDs are stable ASCII keys up to 63 bytes; labels are UTF-8 up to 48 bytes and group tags up to 12 bytes. HZDP v2 deploys these catalogs, defaults, the four currently implemented capability bits, and profile app title/subtitle. The Service Center can send the edited dossier and branding profile over USB without reflashing. Firmware loads it at boot and after commit; the dossier editor, chat labels, mesh group tag, local permission checks, boot title and home footer use the active profile. Network dossier ranks remain self-asserted and are not authenticated by a game authority.
- `boot`: profile name/subtitle and optional logo asset reference.
- `network.initialSetup`: region, hop limit, transmit enabled, node role. A null value means “leave the current device value unchanged / not configured by this baseline.”
- `network.channels`: optional channel entries. The baseline intentionally contains no fabricated channel names or keys; configured channels can be added in Profile Designer. Channel secret material is referenced separately rather than embedded in a normal export.
- `chatChannelAssignments`: current application defaults (general 0, group 1, announcements 2), sourced from both existing config headers.

## Source fidelity and limitations

Baseline menu labels, rank/group lists, default dossier strings, theme palettes, region/role codes and current chat-channel indices are taken from the existing firmware sources listed in each profile's `source` block. The permission mapping and actual radio-channel contents are not inferred: they require a separate source audit and/or explicit configuration before a profile can be marked ready for deployment.

The dossier and basic branding slice has host schema validation, deterministic HZDP v2 encoding, bounded HZSC/2 transfer, CRC and semantic validation, checked atomic persistence, boot-time/live runtime loading, and a no-reflash Service Center action. Theme palettes, navigation, boot logo assets, network configuration and map assets remain outside HZDP v2 and are subsequent runtime/deployment stages.


## Confirmed capability IDs

- `chat.announcements.send`: send to the announcements channel; source threshold is rank index 2.
- `map.poi.publish.global`: publish a map point to the general channel; source threshold is rank index 2. Publishing to a group or sharing directly with a contact is separate.
- `map.poi.delete.any`: local UI permission to delete another author's map point; source threshold is rank index 3. The current network delete protocol trusts the peer's self-asserted dossier rank and must not be treated as secure authorization.

Ownership checks for editing/deleting one's own map points remain object-level rules, not profile capabilities. PIN-protected editing of one's own dossier is an OS-level local gate, not a rank capability.
