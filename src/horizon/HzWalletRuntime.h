#pragma once
#include "horizon_target.h"
#ifdef HORIZON_UI
#include "horizon/HzWalletStore.h"
#include "horizon/HzWalletProtocol.h"
#if defined(HORIZON_PACKET_LINK) && (defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32))
#include "horizon/HorizonConfig.h"
#endif
#if defined(ARCH_PORTDUINO)
#include "PortduinoFS.h"
#define HZ_WALLET_HAS_FILESYSTEM 1
#elif defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)
#include "LittleFS.h"
#define HZ_WALLET_HAS_FILESYSTEM 1
#else
#define HZ_WALLET_HAS_FILESYSTEM 0
#endif
#if defined(HORIZON_PACKET_LINK) && (defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32))
#include <esp_mac.h>
#endif
#include <stdio.h>
#include <string.h>
namespace HzWallet {
#if HZ_WALLET_HAS_FILESYSTEM
class HorizonWalletSlots final : public WalletSlots {
    static auto &filesystem() noexcept {
#if defined(ARCH_PORTDUINO)
        return PortduinoFS;
#else
        return LittleFS;
#endif
    }

public:
    Read read(uint8_t slot, uint8_t *dst, size_t cap, size_t &used) noexcept override {
        char path[20];
        snprintf(path, sizeof(path), "/wallet.%c", slot ? 'b' : 'a');
#if defined(ARCH_PORTDUINO)
        if (!PortduinoFS.exists(path))
            return PortduinoFS.exists("/wallet.log.00000000") && !PortduinoFS.exists(slot ? "/wallet.a" : "/wallet.b")
                ? Read::Error : Read::Missing;
        File file = PortduinoFS.open(path, "r");
#else
        if (!LittleFS.exists(path))
            return LittleFS.exists("/wallet.log.00000000") && !LittleFS.exists(slot ? "/wallet.a" : "/wallet.b")
                ? Read::Error : Read::Missing;
        File file = LittleFS.open(path, "r");
#endif
        // An existing slot that cannot be opened is an I/O fault, not an
        // absent wallet. Treating it as Missing could initialize a zero
        // balance over a transiently unreadable ledger.
        if (!file) return Read::Error;
        const size_t size = (size_t)file.size();
        if (size > cap) { used = size; file.close(); return Read::TooLarge; }
        const size_t readBytes = file.read(dst, size);
        file.close();
        if (readBytes != size) return Read::Error;
        used = size;
        return Read::Found;
    }

    Write replace(uint8_t slot, const uint8_t *data, size_t size) noexcept override {
        char path[20];
        snprintf(path, sizeof(path), "/wallet.%c", slot ? 'b' : 'a');
        return replaceFile(path, "/wallet.slot.tmp", data, size) ? Write::Durable : Write::Indeterminate;
    }

    ArchiveRead readArchive(uint32_t owner, uint32_t index, Entry &entry) const noexcept override {
        char path[32];
        snprintf(path, sizeof(path), "/wallet.log.%08lx", (unsigned long)index);
        auto &fs = filesystem();
        File file = fs.open(path, "r");
        if (!file) return ArchiveRead::Fault;
        uint8_t bytes[kArchiveBytes];
        const size_t size = (size_t)file.size();
        const bool ok = size <= sizeof(bytes) && file.read(bytes, size) == size;
        file.close();
        return ok && decodeArchive(owner, index, bytes, entry, size) ? ArchiveRead::Found : ArchiveRead::Fault;
    }

    bool canArchive(uint32_t index) const noexcept override {
        return archiveFits(index) && canGrow();
    }

    bool canGrow() const noexcept override {
#if !defined(ARCH_PORTDUINO)
        // Keep flash space for replacements of both active snapshots, including
        // LittleFS metadata copy-on-write and a temporary record.
        constexpr size_t reserve = kMaxEncodedSnapshotBytes + 32 * 1024;
        const size_t total = LittleFS.totalBytes();
        const size_t used = LittleFS.usedBytes();
        if (used > total || total - used < reserve) return false;
#endif
        return true;
    }

    ArchiveWrite archive(uint32_t owner, uint32_t index, const Entry &entry) noexcept override {
        if (!canArchive(index)) return ArchiveWrite::Full;
        char path[32];
        snprintf(path, sizeof(path), "/wallet.log.%08lx", (unsigned long)index);
        uint8_t bytes[kArchiveBytes];
        const auto size = encodeArchive(owner, index, entry, bytes);
        return replaceFile(path, "/wallet.log.tmp", bytes, size) ? ArchiveWrite::Durable : ArchiveWrite::Fault;
    }

private:
    static bool replaceFile(const char *path, const char *temp, const uint8_t *data, size_t size) noexcept {
        auto &fs = filesystem();
        if (fs.exists(temp) && !fs.remove(temp)) return false;
        File file = fs.open(temp, "w");
        if (!file) return false;
        const size_t written = file.write(data, size);
        file.flush();
        file.close();
        if (written != size) { fs.remove(temp); return false; }
        // On interruption the previous slot retains its generation and still
        // owns any uncommitted archive record.
        if (fs.exists(path) && !fs.remove(path)) { fs.remove(temp); return false; }
        if (!fs.rename(temp, path)) { fs.remove(temp); return false; }
        File verify = fs.open(path, "r");
        if (!verify) return false;
        bool valid = (size_t)verify.size() == size;
        uint8_t check[64];
        for (size_t offset = 0; valid && offset < size;) {
            const size_t chunk = size - offset < sizeof(check) ? size - offset : sizeof(check);
            valid = verify.read(check, chunk) == chunk && memcmp(check, data + offset, chunk) == 0;
            offset += chunk;
        }
        verify.close();
        return valid;
    }
};

class HorizonWalletRuntime {
public:
    BootResult open(uint32_t owner) noexcept {
        const auto status = openLedger(owner);
#if defined(HORIZON_PACKET_LINK) && (defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32))
        auto &config = HorizonConfig::instance();
        if (status == BootResult::Ready && config.walletProfilePending) {
            if (config.walletProfileOwner != ledger_.state().owner) return BootResult::OwnerMismatch;
            TxId id{};
            for (size_t i = 0; i < sizeof(id.bytes); ++i) {
                const auto top = config.walletProfileOperation[2 * i];
                const auto bottom = config.walletProfileOperation[2 * i + 1];
                id.bytes[i] = static_cast<uint8_t>((hexDigit(top) << 4) | hexDigit(bottom));
            }
            const auto result = ledger_.replaceProfileBalance(id, config.walletProfileBalance);
            if (result != Result::Ok && result != Result::Duplicate) return BootResult::IoError;
            config.walletProfilePending = false;
            if (!config.save()) {
                config.walletProfilePending = true;
                return BootResult::IoError;
            }
        }
#endif
        return status;
    }

    BootResult openRadio(uint32_t node) noexcept {
        const auto status = open(node);
        if (status != BootResult::Ready || ledger_.state().activeRadioNode() == node) return status;
        const auto updated = ledger_.setRadioNode(node);
        if (updated == Result::Ok) return BootResult::Ready;
        return updated == Result::NotReady ? BootResult::PendingRadioIdentity : BootResult::IoError;
    }

private:
    static unsigned hexDigit(char digit) noexcept {
        return digit <= '9' ? digit - '0' : digit - 'a' + 10;
    }
    BootResult openLedger(uint32_t owner) noexcept {
        if (!owner || owner == UINT32_MAX) {
            ledger_.invalidate();
            return result_ = BootResult::NoOwner;
        }
        if (owner_ == owner && result_ == BootResult::Ready && ledger_.ready()) return result_;
        uint64_t device = 0;
#if defined(HORIZON_PACKET_LINK) && (defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32))
        uint8_t mac[6] = {};
        if (esp_efuse_mac_get_default(mac) != ESP_OK) return result_ = BootResult::IoError;
        for (const uint8_t byte : mac) device = (device << 8) | byte;
        if (!device) return result_ = BootResult::NoOwner;
#endif
        owner_ = owner;
        result_ = bootWallet(journal_, owner, ledger_, device);
        if (result_ == BootResult::Ready && ledger_.cancelProbes() != Result::Ok)
            result_ = BootResult::IoError;
        return result_;
    }
public:
    Result checkReset() noexcept {
#if !defined(ARCH_PORTDUINO)
        if (!LittleFS.totalBytes()) return Result::StorageUncertain;
#endif
        if (result_ != BootResult::Ready && result_ != BootResult::NoOwner)
            return Result::StorageUncertain;
        return checkResetJournal(journal_, ledger_);
    }
    BootResult result() const noexcept { return result_; }
    const Ledger &ledger() const noexcept { return ledger_; }
    Result clearHistory() noexcept {
        return result() == BootResult::Ready ? ledger_.clearHistory() : Result::NotReady;
    }
    Protocol &protocol() noexcept { return protocol_; }
    Result beginEvent(const TxId &id, uint32_t issuer, uint64_t economy, bool carry) noexcept {
        return ledger_.beginEvent(id, issuer, economy, carry);
    }
    Result creditGrant(const TxId &id, uint32_t issuer, uint64_t amount, uint64_t economy) noexcept {
        return ledger_.creditGrant(id, issuer, amount, economy);
    }
    Result reserveProbe(const TxId &id, uint32_t peer, uint64_t amount, const Comment &comment) noexcept {
        return ledger_.prepareOutgoing(id, peer, amount, comment, true);
    }
    Result confirmProbe(const TxId &id) noexcept { return ledger_.confirmProbe(id); }
    Result cancelProbes() noexcept { return ledger_.cancelProbes(); }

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
    BootResult openRadio(uint32_t node) noexcept { return open(node); }
    Result checkReset() noexcept { return Result::StorageUncertain; }
    BootResult result() const noexcept { return BootResult::IoError; }
    const Ledger &ledger() const noexcept { return ledger_; }
    Result clearHistory() noexcept {
        return result() == BootResult::Ready ? ledger_.clearHistory() : Result::NotReady;
    }
    Protocol &protocol() noexcept { return protocol_; }
    Result beginEvent(const TxId &id, uint32_t issuer, uint64_t economy, bool carry) noexcept {
        return ledger_.beginEvent(id, issuer, economy, carry);
    }
    Result creditGrant(const TxId &id, uint32_t issuer, uint64_t amount, uint64_t economy) noexcept {
        return ledger_.creditGrant(id, issuer, amount, economy);
    }
    Result reserveProbe(const TxId &id, uint32_t peer, uint64_t amount, const Comment &comment) noexcept {
        return ledger_.prepareOutgoing(id, peer, amount, comment, true);
    }
    Result confirmProbe(const TxId &id) noexcept { return ledger_.confirmProbe(id); }
    Result cancelProbes() noexcept { return ledger_.cancelProbes(); }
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
