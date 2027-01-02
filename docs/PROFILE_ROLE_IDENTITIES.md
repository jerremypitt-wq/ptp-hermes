# Stable identity for dossier ranks and groups

Status: implementation contract for profile/network compatibility, 2026-12-07.

## Rule

The profile's immutable option `id` is the canonical internal key. The display `label` and short `tag` are presentation only and may be localized or renamed. `legacyIndex` is a local compatibility slot for older firmware/config files; it must never be treated as a cross-profile identity.

- Rank IDs `rank.0`..`rank.3` are intentionally shared between the two built-in profiles. The four ordered tiers map as follows: Horizon `Новичок` ↔ Hermes `Рядовой`; `Опытный` ↔ `Сержант`; `Ветеран` ↔ `Офицер`; `Мастер` ↔ `Командир`. This preserves the user's example and the common four-tier ladder. Renaming any label does not change the key.
- Built-in faction catalogs are not semantically interchangeable merely because their legacy indices match. Their keys are now namespaced (`group.hermes.N` and `group.horizon.N`). A game organizer's shared profile assigns the same group key to devices that represent the same actual game faction; its localized labels may differ.
- The Service Center limits a profile to **15 groups total**. Existing IDs and legacy indices remain stable. Deletion of a referenced default/access rank remains blocked.

## Wire protocol: stable IDs only

The only accepted dossier beacon is `GM:DOSSIER2:<rank-key>:<group-key>:<epoch>:<callsign>`. The numeric `GM:DOSSIER` envelope is retired and silently discarded; no mixed-version negotiation or dual transmission is planned because all field devices can be reflashed together.

The active profile's immutable IDs are placed on the wire. Numeric rank/group indexes remain local UI selectors only and are translated to canonical IDs before transmission. Receivers validate and store stable IDs, then resolve them through the local profile for presentation. Unknown IDs remain neutral/unknown; they must never be silently reinterpreted as local index zero.

The on-device dossier directory is stored only as v3 stable-key rows. Previous numeric/v2 rows are not migrated and are ignored; the next valid update writes the new v3 file. This is an intentional format break for the coordinated firmware rollout.

Key-based identity is not authorization: privileged actions still require the separately specified organizer-signed grant and authenticated Meshtastic sender.

## Compatibility invariants

- A theme, brand, profile label or menu change must not change packet format, channel assignment, node identity or chat routing.
- Group membership is classification metadata. It must not be used as an implicit destination or capability unless a separate protocol operation explicitly defines that behavior.
- Unknown profile IDs and future keys are data, not fatal protocol errors.
- Profiles do not overwrite firmware/NVS/LittleFS or clear stored player data.

## Device configuration and extended catalogs

The character's rank and group are stored as stable keys in the device
configuration. On the first portable-profile replacement, a device with
legacy numeric selections resolves them against its previous catalog and
saves the keys with the new profile slot. USB provisioning and the local
dossier editor can select the complete installed HZDP catalogs.

A saved key missing from the current profile remains in the character and
Dossier2 beacon with a neutral label. Selecting a rank from the extended
catalog does not grant capabilities reserved for the four legacy permission
slots. Arbitrary attachments in exported `.hprofile` archives are still
desktop data. The boot logo is an explicitly supported HZDP resource.

## Wire envelope implementation checkpoint (2026-12-08)

A bounded C++ codec now defines and native-tests the versioned envelope:

`GM:DOSSIER2:<rankId>:<groupId>:<epoch>:<callsign>`

The codec accepts stable ASCII keys (letters/digits/dot/underscore/hyphen),
caps each key at 63 bytes, caps callsign at 39 bytes and the complete payload
at the Meshtastic text budget of 220 bytes, checks decimal epoch overflow,
and leaves colons in the callsign intact. It rejects malformed IDs and does
not infer identity from labels.

The receiver now recognizes only Dossier2, validates it with the codec, and persists
rank/group IDs alongside derived local presentation fields in v3 dossier rows.
Numeric legacy rows and v2 rows are intentionally ignored. Rank keys `rank.0`–`rank.3` resolve identically across both
built-in profiles. Only `group.hermes.N` resolves to a Hermes local index;
`group.horizon.N` and custom IDs remain intact. Contact-card rendering now shows an explicit
"Подразделение другого профиля" label instead of presenting local group 0 as
if it were the sender's group. Unknown rank keys likewise render as
"Звание другого профиля" rather than being mislabeled as the lowest rank.

**Transmit uses only `GM:DOSSIER2`.** The local rank/group selectors are
converted to stable IDs before encoding. Unknown but syntactically valid profile
IDs are preserved in the dossier directory and rendered neutrally when this
firmware cannot resolve them locally.


### Stable-key receive and storage checkpoint

- Intercepts stable Dossier2 and retired numeric Dossier frames before chat history; legacy frames are dropped.
- Malformed Dossier2 payloads are ignored; unknown but valid stable IDs are preserved.
- Persists stable rank/group IDs in `/horizon.dos` v3 rows.
- Does not migrate legacy dossier files; coordinated reflashing is the rollout assumption.
- C++ host tests verify shared rank mapping and that Horizon/custom group keys
  cannot be mistaken for Hermes group indexes.


### Receiver UI fallback

The contact-card formatter and sender label now resolve stable rank/group keys
before selecting local strings. A key that cannot be resolved by this firmware
profile is rendered with a neutral "другого профиля" label. Numeric indexes
remain a local presentation cache only; they are not used to reinterpret an
unknown stable group.


## CI fixture correction (2026-12-08)

The host receive-path harness now includes the Dossier2 codec declaration,
versioned prefix constants, and a stable-key persistence stub. This keeps the
extracted production receive methods compiling against the same interface as
HorizonStore without pretending the fixture performs LittleFS persistence.

The Windows desktop test failure was an accidental literal backslash-n inserted
between the embedded-package button and package-info label during a GUI edit.
The source line is corrected; the follow-up Windows run must pass import,
Tk smoke, frozen one-file smoke and the package/catalog tests before an offline
release is considered validated.
