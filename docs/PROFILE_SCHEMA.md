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
- `dossier`: callsign/name defaults, rank and group catalogs, and access profiles. The currently confirmed local capabilities are `chat.announcements.send`, `map.poi.publish.global`, and `map.poi.delete.any`; built-in rank presets map these to the original rank thresholds. The Service Center now edits these access presets by stable rank `legacyIndex`; it preserves additional unknown permission IDs rather than discarding them. These are local UI/action capabilities only: network dossier ranks are self-asserted and are not authenticated by a game authority. The editor does not deploy the profile to a device and does not itself enforce the permissions in firmware.
- `boot`: profile name/subtitle and optional logo asset reference.
- `network.initialSetup`: region, hop limit, transmit enabled, node role. A null value means “leave the current device value unchanged / not configured by this baseline.”
- `network.channels`: optional channel entries. The baseline intentionally contains no fabricated channel names or keys; configured channels can be added in Profile Designer. Channel secret material is referenced separately rather than embedded in a normal export.
- `chatChannelAssignments`: current application defaults (general 0, group 1, announcements 2), sourced from both existing config headers.

## Source fidelity and limitations

Baseline menu labels, rank/group lists, default dossier strings, theme palettes, region/role codes and current chat-channel indices are taken from the existing firmware sources listed in each profile's `source` block. The permission mapping and actual radio-channel contents are not inferred: they require a separate source audit and/or explicit configuration before a profile can be marked ready for deployment.

Schema validation is the first deliverable. Runtime loading, profile migration, atomic deployment and Service Center UI are subsequent implementation stages.


## Confirmed capability IDs

- `chat.announcements.send`: send to the announcements channel; source threshold is rank index 2.
- `map.poi.publish.global`: publish a map point to the general channel; source threshold is rank index 2. Publishing to a group or sharing directly with a contact is separate.
- `map.poi.delete.any`: local UI permission to delete another author's map point; source threshold is rank index 3. The current network delete protocol trusts the peer's self-asserted dossier rank and must not be treated as secure authorization.

Ownership checks for editing/deleting one's own map points remain object-level rules, not profile capabilities. PIN-protected editing of one's own dossier is an OS-level local gate, not a rank capability.

### Набор значков главного меню

В Сервисном Центре откройте «Профили» → «Темы». «Классика» соответствует исходному набору, «Контур» — Tactical Outline, «Геометрия» — Tactical Geometry, «Заливка» — Tactical Solid. В каждой карточке три одинаковых по назначению значка в цветах выбранной темы. Нажмите на значки или название, чтобы сразу увидеть своё меню целиком. При смене диагонали сохраняется явно выбранный экран. Для переноса на ПДА используйте «Перенести профиль».

Необязательное поле `ui.menuIconSet` принимает `legacy`, `tactical-outline`, `tactical-geometry` или `tactical-solid`. Отсутствие поля соответствует `legacy`. Тактический набор распространяется в HZDP v7: после блока тем следуют байт режима логотипа (0–3), содержимое логотипа для режима 3 и байт набора (1–3 соответственно). Пакеты HZDP v4–v6 сохраняют прежние значки.
