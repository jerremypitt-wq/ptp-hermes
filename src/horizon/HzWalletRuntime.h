#pragma once
#include "horizon_target.h"
#ifdef HORIZON_UI
#include "horizon/HzWalletStore.h"
#include "horizon/HzWalletProtocol.h"
#if defined(ARCH_PORTDUINO)
#include "PortduinoFS.h"
#define HZ_WALLET_HAS_FILESYSTEM 1
#elif defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
#include "LittleFS.h"
#define HZ_WALLET_HAS_FILESYSTEM 1
#else
#define HZ_WALLET_HAS_FILESYSTEM 0
#endif
#include <stdio.h>
#include <string.h>
namespace HzWallet {
#if HZ_WALLET_HAS_FILESYSTEM
class HorizonWalletSlots final : public WalletSlots {
public:
    Read read(uint8_t slot, uint8_t *dst, size_t cap, size_t &used) noexcept override {
        char path[20];
        snprintf(path, sizeof(path), "/wallet.%c", slot ? 'b' : 'a');
#if defined(ARCH_PORTDUINO)
        if (!PortduinoFS.exists(path)) return Read::Missing;
        File file = PortduinoFS.open(path, "r");
#else
        if (!LittleFS.exists(path)) return Read::Missing;
        File file = LittleFS.open(path, "r");
#endif
        // An existing slot that cannot be opened is an I/O fault, not an
        // absent wallet. Treating it as Missing could initialize a zero
        // balance over a transiently unreadable ledger.
        if (!file) return Read::Error;
        const size_t size = (size_t)file.size();
        if (size > cap) { file.close(); return Read::TooLarge; }
        const size_t readBytes = file.read(dst, size);
        file.close();
        if (readBytes != size) return Read::Error;
        used = size;
        return Read::Found;
    }

    Write replace(uint8_t slot, const uint8_t *data, size_t size) noexcept override {
        char path[20], temp[24];
        snprintf(path, sizeof(path), "/wallet.%c", slot ? 'b' : 'a');
        snprintf(temp, sizeof(temp), "/wallet.%c.tmp", slot ? 'b' : 'a');
#if defined(ARCH_PORTDUINO)
        auto &fs = PortduinoFS;
#else
        auto &fs = LittleFS;
#endif
        if (fs.exists(temp)) fs.remove(temp);
        File file = fs.open(temp, "w");
        if (!file) return Write::Indeterminate;
        const size_t written = file.write(data, size);
        file.flush();
        file.close();
        if (written != size) { fs.remove(temp); return Write::Indeterminate; }
        // The opposite slot retains the previous generation across interruption.
        if (fs.exists(path) && !fs.remove(path)) { fs.remove(temp); return Write::Indeterminate; }
        if (!fs.rename(temp, path)) { fs.remove(temp); return Write::Indeterminate; }
        File verify = fs.open(path, "r");
        if (!verify || (size_t)verify.size() != size) {
            if (verify) verify.close();
            return Write::Indeterminate;
        }
        uint8_t check[kSnapshotBytes];
        const size_t readBack = verify.read(check, size);
        verify.close();
        if (readBack != size || memcmp(check, data, size) != 0) return Write::Indeterminate;
        return Write::Durable;
    }
};

class HorizonWalletRuntime {
public:
    BootResult open(uint32_t owner) noexcept {
        if (!owner) return result_ = BootResult::NoOwner;
        if (owner_ == owner && result_ == BootResult::Ready && ledger_.ready()) return result_;
        owner_ = owner;
        return result_ = bootWallet(journal_, owner, ledger_);
    }
    BootResult result() const noexcept { return result_; }
    const Ledger &ledger() const noexcept { return ledger_; }
    Protocol &protocol() noexcept { return protocol_; }
    Result creditGrant(const TxId &id, uint32_t issuer, uint64_t amount, uint64_t economy) noexcept {
        return ledger_.creditGrant(id, issuer, amount, economy);
    }
    Result prepareOutgoing(const TxId &id, uint32_t peer, uint64_t amount) noexcept {
        return ledger_.prepareOutgoing(id, peer, amount);
    }

private:
    HorizonWalletSlots slots_;
    WalletJournal journal_{slots_};
    JournalStateAdapter durable_{journal_};
    Ledger ledger_{durable_};
    Protocol protocol_{ledger_};
    uint32_t owner_ = 0;
    BootResult result_ = BootResult::NoOwner;
};

inline HorizonWalletRuntime &runtime() {
    static HorizonWalletRuntime instance;
    return instance;
}
#else
// Host/UI contract builds without a mounted filesystem fail closed. Production
// ESP32 and Portduino builds use the real dual-slot adapter above.
class HorizonWalletSlots final : public WalletSlots {
public:
    Read read(uint8_t, uint8_t *, size_t, size_t &) noexcept override { return Read::Error; }
    Write replace(uint8_t, const uint8_t *, size_t) noexcept override { return Write::Indeterminate; }
};
class HorizonWalletRuntime {
public:
    BootResult open(uint32_t owner) noexcept {
        return owner ? BootResult::IoError : BootResult::NoOwner;
    }
    BootResult result() const noexcept { return BootResult::IoError; }
    const Ledger &ledger() const noexcept { return ledger_; }
    Protocol &protocol() noexcept { return protocol_; }
    Result creditGrant(const TxId &id, uint32_t issuer, uint64_t amount, uint64_t economy) noexcept {
        return ledger_.creditGrant(id, issuer, amount, economy);
    }
    Result prepareOutgoing(const TxId &id, uint32_t peer, uint64_t amount) noexcept {
        return ledger_.prepareOutgoing(id, peer, amount);
    }
private:
    HorizonWalletSlots slots_;
    WalletJournal journal_{slots_};
    JournalStateAdapter durable_{journal_};
    Ledger ledger_{durable_};
    Protocol protocol_{ledger_};
};
inline HorizonWalletRuntime &runtime() {
    static HorizonWalletRuntime instance;
    return instance;
}
#endif
} // namespace HzWallet
#endif // HORIZON_UI
