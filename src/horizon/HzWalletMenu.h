#pragma once
#include <stdint.h>

namespace HzWallet {
enum class HomeTile : uint8_t {
    GeneralChat, GroupChat, Announcements, Contacts, OpenChats,
    Dossier, Wallet, Settings, Map
};

// The 3.5-inch home grid has exactly eight slots. When the wallet is enabled,
// it replaces Dossier in slot 5; Dossier moves into Settings. When disabled,
// the original home menu remains byte-for-byte equivalent in its semantics.
inline HomeTile homeTileAt(uint8_t slot, bool walletEnabled) noexcept {
    switch (slot) {
    case 0: return HomeTile::GeneralChat;
    case 1: return HomeTile::GroupChat;
    case 2: return HomeTile::Announcements;
    case 3: return HomeTile::Contacts;
    case 4: return HomeTile::OpenChats;
    case 5: return walletEnabled ? HomeTile::Wallet : HomeTile::Dossier;
    case 6: return HomeTile::Settings;
    default: return HomeTile::Map;
    }
}
inline bool dossierInSettings(bool walletEnabled) noexcept { return walletEnabled; }
inline bool validHomeSlot(uint8_t slot) noexcept { return slot < 8; }
} // namespace HzWallet
