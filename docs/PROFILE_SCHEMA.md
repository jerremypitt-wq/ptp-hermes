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
- `dossier`: callsign/name defaults, rank and group catalogs, and access-profile placeholders. Original permission semantics have not yet been mapped to stable capability IDs, so the built-in access presets are marked as requiring that audit and are not treated as finalized permissions.
- `boot`: profile name/subtitle and optional logo asset reference.
- `network.initialSetup`: region, hop limit, transmit enabled, node role. A null value means “leave the current device value unchanged / not configured by this baseline.”
- `network.channels`: optional channel entries. The baseline intentionally contains no fabricated channel names or keys; configured channels can be added in Profile Designer. Channel secret material is referenced separately rather than embedded in a normal export.
- `chatChannelAssignments`: current application defaults (general 0, group 1, announcements 2), sourced from both existing config headers.

## Source fidelity and limitations

Baseline menu labels, rank/group lists, default dossier strings, theme palettes, region/role codes and current chat-channel indices are taken from the existing firmware sources listed in each profile's `source` block. The permission mapping and actual radio-channel contents are not inferred: they require a separate source audit and/or explicit configuration before a profile can be marked ready for deployment.

Schema validation is the first deliverable. Runtime loading, profile migration, atomic deployment and Service Center UI are subsequent implementation stages.
