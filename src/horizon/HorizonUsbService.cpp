#include "horizon_target.h"
#ifdef HORIZON_UI

#include "horizon/HorizonUsbService.h"
#include "horizon/HorizonConfig.h"
#include <Arduino.h>

#if defined(ARDUINO_USB_MODE) && ARDUINO_USB_MODE == 1
#include <HWCDC.h>
#include <esp_system.h>
#include <soc/rtc_cntl_reg.h>
#include <soc/soc.h>
#include <stdio.h>
#include <string.h>

#ifdef HORIZON_PACKET_LINK
#include "horizon/HzWalletGrant.h"
#include "horizon/HzWalletRuntime.h"
#include <Ed25519.h>
#include <Preferences.h>
#include <SHA256.h>
#endif

namespace {
HWCDC serviceUsb;
char commandLine[272];
bool discardCommand = false;
size_t commandLength = 0;
const char *serviceVersion = "unknown";
const char *servicePanel = "unknown";

void writeLine(const char *line)
{
    serviceUsb.write(reinterpret_cast<const uint8_t *>(line), strlen(line));
    serviceUsb.flush();
}

#ifdef HORIZON_PACKET_LINK
bool decodeHex(const char *text, uint8_t *bytes, size_t count)
{
    if (strlen(text) != count * 2) return false;
    for (size_t i = 0; i < count * 2; ++i) {
        const char ch = text[i];
        const unsigned nibble = ch >= '0' && ch <= '9' ? ch - '0' :
                                ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : 16;
        if (nibble >= 16) return false;
        if (i % 2 == 0) bytes[i / 2] = uint8_t(nibble << 4);
        else bytes[i / 2] |= uint8_t(nibble);
    }
    return true;
}

uint32_t organizerId(const uint8_t *key)
{
    SHA256 hash;
    hash.update(key, 32);
    uint8_t digest[32];
    hash.finalize(digest, sizeof(digest));
    return HzWallet::get32(digest);
}

void provisionWalletKey(char *arguments)
{
    char *separator = strchr(arguments, ' ');
    if (!separator) { writeLine("HZSC/1 WALLET_KEY INVALID\n"); return; }
    *separator = '\0';
    static uint8_t failedAttempts = 0;
    static uint32_t lockedAt = 0;
    const uint32_t now = millis();
    if (failedAttempts >= 5) {
        if (now - lockedAt < 30000) { writeLine("HZSC/1 WALLET_KEY DENIED\n"); return; }
        failedAttempts = 0;
    }
    const auto &cfg = HorizonConfig::instance();
    if (!cfg.masterPin[0] || !strcmp(cfg.masterPin, "0000") || strcmp(arguments, cfg.masterPin)) {
        if (++failedAttempts == 5) lockedAt = now;
        writeLine("HZSC/1 WALLET_KEY DENIED\n");
        return;
    }
    failedAttempts = 0;
    uint8_t key[32];
    if (!decodeHex(separator + 1, key, sizeof(key)) || !organizerId(key)) {
        writeLine("HZSC/1 WALLET_KEY INVALID\n");
        return;
    }
    Preferences storage;
    if (!storage.begin("hz-wallet")) { writeLine("HZSC/1 WALLET_KEY STORAGE\n"); return; }
    if (storage.isKey("organizer")) {
        uint8_t existing[sizeof(key)];
        const bool same = storage.getBytes("organizer", existing, sizeof(existing)) == sizeof(existing) &&
                          memcmp(existing, key, sizeof(key)) == 0;
        writeLine(same ? "HZSC/1 WALLET_KEY OK\n" : "HZSC/1 WALLET_KEY ALREADY_SET\n");
        return;
    }
    writeLine(storage.putBytes("organizer", key, sizeof(key)) == sizeof(key)
        ? "HZSC/1 WALLET_KEY OK\n" : "HZSC/1 WALLET_KEY STORAGE\n");
}

void applyWalletGrant(const char *argument)
{
    uint8_t bytes[HzWallet::kGrantSigningBytes + 64];
    if (!decodeHex(argument, bytes, sizeof(bytes)) || memcmp(bytes, "HZWGRANT", 8) != 0) {
        writeLine("HZSC/1 WALLET_GRANT INVALID\n");
        return;
    }
    HzWallet::Grant grant{};
    memcpy(grant.id.bytes, bytes + 8, 16);
    grant.recipient = HzWallet::get32(bytes + 24);
    grant.amount = HzWallet::get64(bytes + 28);
    grant.issuer = HzWallet::get32(bytes + 36);
    grant.issuedAt = HzWallet::get64(bytes + 40);
    grant.economy = HzWallet::get64(bytes + 48);
    const auto &cfg = HorizonConfig::instance();
    if (!HzWallet::validGrant(grant) || grant.recipient != cfg.meshNode) {
        writeLine("HZSC/1 WALLET_GRANT INVALID\n");
        return;
    }
    Preferences storage;
    uint8_t key[32];
    if (!storage.begin("hz-wallet", true) ||
        storage.getBytes("organizer", key, sizeof(key)) != sizeof(key) ||
        organizerId(key) != grant.issuer ||
        !Ed25519::verify(bytes + HzWallet::kGrantSigningBytes, key, bytes, HzWallet::kGrantSigningBytes)) {
        writeLine("HZSC/1 WALLET_GRANT DENIED\n");
        return;
    }
    auto &wallet = HzWallet::runtime();
    if (wallet.open(cfg.meshNode) != HzWallet::BootResult::Ready) {
        writeLine("HZSC/1 WALLET_GRANT STORAGE\n");
        return;
    }
    HzWallet::TxId id{};
    memcpy(id.bytes, grant.id.bytes, sizeof(id.bytes));
    switch (wallet.creditGrant(id, grant.issuer, grant.amount, grant.economy)) {
    case HzWallet::Result::Ok: writeLine("HZSC/1 WALLET_GRANT OK\n"); break;
    case HzWallet::Result::Duplicate: writeLine("HZSC/1 WALLET_GRANT DUPLICATE\n"); break;
    case HzWallet::Result::Full: writeLine("HZSC/1 WALLET_GRANT FULL\n"); break;
    case HzWallet::Result::Overflow: writeLine("HZSC/1 WALLET_GRANT OVERFLOW\n"); break;
    case HzWallet::Result::StorageUncertain: writeLine("HZSC/1 WALLET_GRANT STORAGE\n"); break;
    default: writeLine("HZSC/1 WALLET_GRANT INVALID\n"); break;
    }
}
#endif

void handleCommand(void)
{
    if (!strcmp(commandLine, "HZSC/1 INFO")) {
        char response[128];
        snprintf(response, sizeof(response), "HZSC/1 INFO panel=%s version=%s\n",
                 servicePanel, serviceVersion);
        writeLine(response);
        return;
    }
#ifdef HORIZON_PACKET_LINK
    if (!strcmp(commandLine, "HZSC/1 WALLET_INFO")) {
        const uint32_t owner = HorizonConfig::instance().meshNode;
        auto &wallet = HzWallet::runtime();
        if (wallet.open(owner) != HzWallet::BootResult::Ready) {
            writeLine("HZSC/1 WALLET_INFO STORAGE\n");
            return;
        }
        const auto &state = wallet.ledger().state();
        char response[128];
        snprintf(response, sizeof(response), "HZSC/1 WALLET_INFO %08lx %016llx %llu %llu\n",
                 (unsigned long)owner, (unsigned long long)state.economy,
                 (unsigned long long)state.balance, (unsigned long long)wallet.ledger().reserved());
        writeLine(response);
        return;
    }
    if (!strncmp(commandLine, "HZSC/1 WALLET_KEY ", 18)) {
        provisionWalletKey(commandLine + 18);
        return;
    }
    if (!strncmp(commandLine, "HZSC/1 WALLET_GRANT ", 20)) {
        applyWalletGrant(commandLine + 20);
        return;
    }
#endif
    if (!strncmp(commandLine, "HZSC/1 RIGHTS ", 14)) {
        unsigned values[HorizonStrings::kRankCount] = {};
        char extra = 0;
        const int parsed = sscanf(commandLine + 14, "%u,%u,%u,%u%c",
                                  &values[0], &values[1], &values[2], &values[3], &extra);
        if (HorizonStrings::kRankCount != 4 || parsed != 4 ||
            values[0] > HorizonConfig::kKnownRankPermissions ||
            values[1] > HorizonConfig::kKnownRankPermissions ||
            values[2] > HorizonConfig::kKnownRankPermissions ||
            values[3] > HorizonConfig::kKnownRankPermissions) {
            writeLine("HZSC/1 RIGHTS ERROR\n");
            return;
        }
        HorizonConfig &config = HorizonConfig::instance();
        for (uint8_t i = 0; i < HorizonStrings::kRankCount; ++i)
            config.rankPermissions[i] = (uint8_t)values[i];
        writeLine(config.save() ? "HZSC/1 RIGHTS OK\n" : "HZSC/1 RIGHTS SAVE_ERROR\n");
        return;
    }
    if (!strncmp(commandLine, "HZSC/1 WALLET ", 14)) {
        const char *value = commandLine + 14;
        if ((value[0] != '0' && value[0] != '1') ||
            (value[1] && (value[1] != ' ' || !HorizonConfig::validWalletCurrency(value + 2)))) {
            writeLine("HZSC/1 WALLET ERROR\n");
            return;
        }
        HorizonConfig &config = HorizonConfig::instance();
        const bool previousEnabled = config.walletEnabled;
        char previousCurrency[HorizonConfig::kWalletCurrencyBytes];
        strcpy(previousCurrency, config.walletCurrency);
        config.walletEnabled = value[0] == '1';
        if (value[1])
            strcpy(config.walletCurrency, value + 2);
        if (!config.save()) {
            config.walletEnabled = previousEnabled;
            strcpy(config.walletCurrency, previousCurrency);
            writeLine("HZSC/1 WALLET SAVE_ERROR\n");
        } else {
            writeLine("HZSC/1 WALLET OK\n");
        }
        return;
    }
    if (!strcmp(commandLine, "HZSC/1 BOOT")) {
        // Ответ должен уйти до перезапуска, иначе ПК не успеет закрыть COM-порт.
        writeLine("HZSC/1 READY\n");
        delay(120);
        // Preserve the other RTC options while requesting ROM download mode.
        REG_SET_BIT(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
        esp_restart();
    }
}

} // namespace

namespace HorizonUsbService {
void begin(const char *firmwareVersion, const char *panelId)
{
    serviceVersion = firmwareVersion && *firmwareVersion ? firmwareVersion : "unknown";
    servicePanel = panelId && *panelId ? panelId : "unknown";
    serviceUsb.setRxBufferSize(512);
    serviceUsb.setTxBufferSize(256);
    serviceUsb.begin(115200);
}

void poll(void)
{
    while (serviceUsb.available() > 0) {
        const int value = serviceUsb.read();
        if (value < 0)
            break;
        const char ch = static_cast<char>(value);
        if (ch == '\r')
            continue;
        if (ch == '\n') {
            commandLine[commandLength] = '\0';
            if (!discardCommand)
                handleCommand();
            memset(commandLine, 0, sizeof(commandLine));
            discardCommand = false;
            commandLength = 0;
            continue;
        }
        if (discardCommand || ch == '\0' || commandLength + 1 >= sizeof(commandLine)) {
            discardCommand = true;
            continue;
        }
        commandLine[commandLength++] = ch;
    }
}
} // namespace HorizonUsbService

#else
namespace HorizonUsbService {
void begin(const char *, const char *) {}
void poll(void) {}
}
#endif
#endif
