# HZSC/2 profile bundle v3

The deployable profile payload is a compact binary bundle. HZDP v2 transfers profile ID, app title and subtitle, the full rank catalog, permission mask for every rank, group catalog, and default rank/group indices. Theme palettes, navigation, network configuration and map assets are not included yet and must not be reported as deployed.

## Wire encoding

All integers are unsigned little-endian. The HZSC/2 frame layer carries the bundle in bounded chunks.

| Field | Encoding |
|---|---|
| Header | `HZDP`, version u8 (=3), rank count u8, group count u8, profile ID length u8, app-title length u8, subtitle length u8, home-section count u8 |
| Profile ID | ASCII, 3–96 bytes |
| App title | UTF-8, 1–80 bytes |
| Subtitle | UTF-8, 0–120 bytes |
| Home section | position u8, ID length u8, label length u8, icon length u8, then ID/label/icon bytes (UTF-8 label/icon; stable ASCII ID)\n| Defaults | default rank legacy index u8, default group legacy index u8 |
| Rank | legacy index u8, permission mask u8, stable ID length u8, label length u8, ASCII ID bytes (1–63 bytes), UTF-8 label bytes |
| Group | legacy index u8, stable ID length u8, label length u8, tag length u8, ASCII ID bytes (1–63 bytes), UTF-8 label bytes, tag bytes |

Limits: 64 ranks, 15 groups, 32 home sections, 63 ASCII bytes per stable ID, 48 UTF-8 bytes per label/icon, 12 UTF-8 bytes per group tag, 12288 bytes total. The Settings tile is system-owned at position 6 and is not serialized. The device currently accepts the seven built-in navigation actions and eight built-in icon glyphs; labels, order and glyph selection are profile-controlled. Rank and group stable IDs are preserved verbatim so network dossiers can resolve labels across devices using the same profile. Legacy indices are stable profile-local numeric identifiers in the range 0–255 and are not compacted or renumbered. The four currently implemented device capabilities map to bits 0–3. A profile containing any permission identifier not supported by this firmware revision is rejected, never silently downgraded.

The host computes CRC-32/ISO-HDLC over the exact bundle bytes. HZSC/2 transfer commands carry total size and CRC, then offset-addressed chunks. The device stages the bytes separately and must validate the complete bundle before activating it. A failed transfer or validation must leave the active profile untouched.

## Scope

This format is the first runtime milestone, not the final complete profile serialization. HZDP v2 keeps the editable JSON profile as the source of truth and deploys the current dossier plus branding runtime fields. The next bundle revision will add theme palettes and menu/navigation settings only together with their firmware consumers. The JSON profile remains the editable source of truth in Service Center.
