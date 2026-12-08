# HZSC/2 profile bundle v4

HZDP v4 transfers profile identity and branding, enabled home navigation, the selected profile theme/variant and its full runtime palette, rank/group catalogs, permission masks and default dossier indices. Network configuration and map assets remain host-side.

## Wire encoding

All integers are unsigned little-endian. HZSC/2 carries the bundle in bounded chunks.

| Field | Encoding |
|---|---|
| Header | `HZDP`, version u8 (=4), rank count u8, group count u8, profile ID length u8, title length u8, subtitle length u8, home-section count u8 |
| Profile ID | ASCII, 3–96 bytes |
| App title / subtitle | UTF-8, max 80 / 120 bytes |
| Home section | position, ID length, label length, icon length (u8 each), then stable ID / label / supported icon |
| Theme record | theme ID length u8, variant length u8, ASCII theme ID (1–63), ASCII variant (1–16), then 16 RGB colors as 3-byte values |
| Palette order | bg, panel, panel2, border, accent, accentText, text, textDim, incoming, outgoing, danger, dangerText, dangerFg, ok, headerBg, tileEnd |
| Defaults | default rank legacy index u8, default group legacy index u8 |
| Rank / group | stable ASCII IDs and bounded UTF-8 labels/tags with profile-local legacy indices |

The device applies the selected palette as a color override while retaining its hardware-selected typography family. Settings is system-owned at menu slot 6. The current firmware accepts only the built-in navigation actions and icon glyphs; profile labels, positions and glyph choices are configurable.

The host computes CRC-32/ISO-HDLC over the exact bundle bytes. The device stages chunks separately, validates the complete v4 bundle, then activates it atomically. Invalid or interrupted transfers must leave the active profile untouched. JSON remains the editable source of truth in Service Center.
