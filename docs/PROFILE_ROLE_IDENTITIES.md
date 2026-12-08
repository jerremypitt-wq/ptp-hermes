# Stable identity for dossier ranks and groups

Status: implementation contract for profile/network compatibility, 2026-12-07.

## Rule

The profile's immutable option `id` is the canonical internal key. The display `label` and short `tag` are presentation only and may be localized or renamed. `legacyIndex` is a local compatibility slot for older firmware/config files; it must never be treated as a cross-profile identity.

- Rank IDs `rank.0`..`rank.3` are intentionally shared between the two built-in profiles. The four ordered tiers map as follows: Horizon `Новичок` ↔ Hermes `Рядовой`; `Опытный` ↔ `Сержант`; `Ветеран` ↔ `Офицер`; `Мастер` ↔ `Командир`. This preserves the user's example and the common four-tier ladder. Renaming any label does not change the key.
- Built-in faction catalogs are not semantically interchangeable merely because their legacy indices match. Their keys are now namespaced (`group.hermes.N` and `group.horizon.N`). A game organizer's shared profile assigns the same group key to devices that represent the same actual game faction; its localized labels may differ.
- The Service Center limits a profile to **15 groups total**. Existing IDs and legacy indices remain stable. Deletion of a referenced default/access rank remains blocked.

## Wire protocol evolution (required before runtime rollout)

Current Hermes dossier beacon is legacy `GM:DOSSIER:<rank-index>:<group-index>:...`. Its numeric indices are profile-local and must not be used to interpret mixed profile catalogs. Keep this parser for compatibility/display only.

Introduce a versioned key-based beacon (proposed `GM:DOSSIER2:<rank-key>:<group-key>:<epoch>:<callsign>`) with bounded ASCII keys and explicit version. Receivers:
1. parse/validate the new envelope independently of profile labels;
2. store canonical rank/group keys, not just numeric display indices;
3. resolve the key through the local profile for display;
4. render an unknown key as `Звание <key>` / `Группа <key>` or a neutral unknown label, without rejecting the packet;
5. treat legacy numeric beacons as unverified, profile-local display data; never infer organizer authority from them.

Do not switch transmitters until storage, packet-size/UTF-8 budget, restore path, mixed-version handling and all 3.5/5 builds are implemented and tested. Key-based identity is not authorization: privileged actions still require the separately specified organizer-signed grant and authenticated Meshtastic sender.

## Compatibility invariants

- A theme, brand, profile label or menu change must not change packet format, channel assignment, node identity or chat routing.
- Group membership is classification metadata. It must not be used as an implicit destination or capability unless a separate protocol operation explicitly defines that behavior.
- Unknown profile IDs and future keys are data, not fatal protocol errors.
- Profiles do not overwrite firmware/NVS/LittleFS or clear stored player data.

## Wire envelope implementation checkpoint (2026-12-08)

A bounded C++ codec now defines and native-tests the versioned envelope:

`GM:DOSSIER2:<rankId>:<groupId>:<epoch>:<callsign>`

The codec accepts stable ASCII keys (letters/digits/dot/underscore/hyphen),
caps each key at 63 bytes, caps callsign at 39 bytes and the complete payload
at the Meshtastic text budget of 220 bytes, checks decimal epoch overflow,
and leaves colons in the callsign intact. It rejects malformed IDs and does
not infer identity from labels.

The receiver now recognizes Dossier2, validates it with the codec, and persists
rank/group IDs alongside the local numeric presentation fields in the dossier
file. The file loader migrates legacy rows on read and rewrites them in v2 form
on the next save. Rank keys `rank.0`–`rank.3` resolve identically across both
built-in profiles. Only `group.hermes.N` resolves to a Hermes local index;
`group.horizon.N` and custom IDs remain intact. Contact-card rendering now shows an explicit
"Подразделение другого профиля" label instead of presenting local group 0 as
if it were the sender's group. Unknown rank keys likewise render as
"Звание другого профиля" rather than being mislabeled as the lowest rank.

**Transmit is still legacy `GM:DOSSIER`.** This is intentional until the
profile-aware local settings are connected to the firmware's own dossier editor
and receiver UI can render unknown group labels explicitly. Thus receiving and
storage of stable IDs is implemented; end-to-end mixed-profile display and
Dossier2 broadcast are not yet claimed.


### Stable-key receive and storage checkpoint

- Intercepts both legacy and versioned beacons before chat history.
- Invalid/unknown Dossier2 payloads are ignored without disturbing legacy packets.
- Persists stable rank/group IDs in `/germes.dos` v2 rows.
- Reads the existing legacy row format and preserves callsigns.
- C++ host tests verify shared rank mapping and that Horizon/custom group keys
  cannot be mistaken for Hermes group indexes.


### Receiver UI fallback

The contact-card formatter and sender label now resolve stable rank/group keys
before selecting local strings. A key that cannot be resolved by this firmware
profile is rendered with a neutral "другого профиля" label. Numeric indexes
remain a local compatibility field only; they are not used to reinterpret an
unknown stable group.


## CI fixture correction (2026-12-08)

The host receive-path harness now includes the Dossier2 codec declaration,
versioned prefix constants, and a stable-key persistence stub. This keeps the
extracted production receive methods compiling against the same interface as
GermesStore without pretending the fixture performs LittleFS persistence.

The Windows desktop test failure was an accidental literal backslash-n inserted
between the embedded-package button and package-info label during a GUI edit.
The source line is corrected; the follow-up Windows run must pass import,
Tk smoke, frozen one-file smoke and the package/catalog tests before an offline
release is considered validated.
