#include "horizon/HzWalletMenu.h"
#include <assert.h>
using namespace HzWallet;
int main() {
    assert(validHomeSlot(0) && validHomeSlot(7) && !validHomeSlot(8));
    assert(homeTileAt(5, false) == HomeTile::Dossier);
    assert(!dossierInSettings(false));
    assert(homeTileAt(5, true) == HomeTile::Wallet);
    assert(dossierInSettings(true));
    assert(homeTileAt(6, true) == HomeTile::Settings);
    assert(homeTileAt(7, true) == HomeTile::Map);
}
