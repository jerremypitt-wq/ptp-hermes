#include "horizon_target.h"
#ifdef HORIZON_UI

#include "horizon/HorizonUsbService.h"
#include "horizon/HorizonConfig.h"
#include "horizon/HorizonProfileRuntime.h"
#include <vector>
#include <Arduino.h>

#if defined(ARDUINO_USB_MODE) && ARDUINO_USB_MODE == 1
#include <HWCDC.h>
#include <esp_system.h>
#include <soc/rtc_cntl_reg.h>
#include <soc/soc.h>
#include <stdio.h>
#include <string.h>
#ifdef HORIZON_PACKET_LINK
#include "horizon/HzWalletRuntime.h"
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

std::vector<uint8_t> profileUpload;
size_t profileReceived = 0;
uint32_t profileUploadCrc = 0;

int hexDigit(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    return -1;
}

void profileBegin(const char *args)
{
    unsigned long length = 0, crc = 0;
    char extra;
    profileUpload.clear();
    profileReceived = 0;
    if (sscanf(args, "%lu %lx%c", &length, &crc, &extra) != 2 ||
        length < 11 || length > HzDossierProfileBundle::MAX_BYTES || crc > UINT32_MAX) {
        writeLine("HZSC/1 PROFILE INVALID\n");
        return;
    }
    profileUpload.resize(length);
    profileUploadCrc = static_cast<uint32_t>(crc);
    writeLine("HZSC/1 PROFILE OK\n");
}

void profileChunk(const char *args)
{
    const char *separator = strchr(args, ' ');
    const size_t digits = strspn(args, "0123456789");
    if (!separator || digits == 0 || digits > 5 || args + digits != separator) {
        writeLine("HZSC/1 PROFILE INVALID\n");
        return;
    }
    unsigned offset = 0;
    for (size_t i = 0; i < digits; ++i) offset = offset * 10 + (args[i] - '0');
    const char *hex = separator + 1;
    const size_t length = strlen(hex);
    if (offset != profileReceived || !length || length % 2 ||
        length / 2 > profileUpload.size() - profileReceived ||
        strspn(hex, "0123456789abcdef") != length) {
        writeLine("HZSC/1 PROFILE INVALID\n");
        return;
    }
    for (size_t i = 0; i < length; i += 2)
        profileUpload[profileReceived++] = static_cast<uint8_t>((hexDigit(hex[i]) << 4) | hexDigit(hex[i + 1]));
    writeLine("HZSC/1 PROFILE OK\n");
}

void applyProfileSettings(const char *arguments, bool replaceBalance = false, bool installBundle = false)
{
#ifdef HORIZON_PACKET_LINK
    auto &config = HorizonConfig::instance();
    auto &wallet = HzWallet::runtime();
    if (config.walletProfilePending && wallet.open(config.meshNode) != HzWallet::BootResult::Ready) {
        writeLine("HZSC/1 PROFILE RECOVERY_PENDING\n");
        return;
    }
    char token[33] = {};
    unsigned long long balance = 0;
    if (replaceBalance) {
        const char *separator = strchr(arguments, ' ');
        if (!separator || separator - arguments != 32 ||
            strspn(arguments, "0123456789abcdef") != 32) {
            writeLine("HZSC/1 PROFILE INVALID\n");
            return;
        }
        memcpy(token, arguments, 32);
        arguments = separator + 1;
        const size_t digits = strspn(arguments, "0123456789");
        if (!digits || digits > 19 || arguments[digits] != ' ') {
            writeLine("HZSC/1 PROFILE INVALID\n");
            return;
        }
        for (size_t i = 0; i < digits; ++i) balance = balance * 10 + (arguments[i] - '0');
        arguments += digits + 1;
    }
#else
    auto &config = HorizonConfig::instance();
    if (replaceBalance) {
        writeLine("HZSC/1 PROFILE UNSUPPORTED\n");
        return;
    }
#endif
    static_assert(HorizonStrings::kRankCount == 4, "HZSC/1 PROFILE expects four ranks");
    unsigned masks[HorizonStrings::kRankCount] = {};
    char enabled = 0;
    int currencyOffset = 0;
    if (sscanf(arguments, "%u,%u,%u,%u %c %n",
               &masks[0], &masks[1], &masks[2], &masks[3], &enabled, &currencyOffset) != 5 ||
        currencyOffset == 0 || (enabled != '0' && enabled != '1') ||
        !HorizonConfig::validWalletCurrency(arguments + currencyOffset)) {
        writeLine("HZSC/1 PROFILE INVALID\n");
        return;
    }
    for (unsigned mask : masks) {
        if (mask > HorizonConfig::kKnownRankPermissions) {
            writeLine("HZSC/1 PROFILE INVALID\n");
            return;
        }
    }

#ifdef HORIZON_PACKET_LINK
    if (replaceBalance) {
        if (wallet.open(config.meshNode) != HzWallet::BootResult::Ready) {
            writeLine("HZSC/1 PROFILE WALLET_UNAVAILABLE\n");
            return;
        }
        const auto nibble = [](char digit) { return digit <= '9' ? digit - '0' : digit - 'a' + 10; };
        HzWallet::TxId id{};
        for (size_t i = 0; i < sizeof(id.bytes); ++i)
            id.bytes[i] = static_cast<uint8_t>((nibble(token[2 * i]) << 4) | nibble(token[2 * i + 1]));
        const auto status = wallet.ledger().checkProfileBalance(id, balance);
        if (status == HzWallet::Result::Duplicate) {
            writeLine("HZSC/1 PROFILE OK\n");
            return;
        }
        if (status != HzWallet::Result::Ok) {
            writeLine(status == HzWallet::Result::NotReady ? "HZSC/1 PROFILE WALLET_BUSY\n" :
                      status == HzWallet::Result::Full ? "HZSC/1 PROFILE WALLET_FULL\n" :
                      "HZSC/1 PROFILE WALLET_REJECTED\n");
            return;
        }
    }
#endif
    const auto previousSlot = config.profileSlot;
    const auto previousCrc = config.profileCrc;
    if (installBundle) {
        const uint8_t slot = previousSlot == 0 ? 1 : 0;
        if (profileUpload.empty() || profileReceived != profileUpload.size() ||
            !HorizonProfileRuntime::stage(slot, profileUpload.data(), profileReceived, profileUploadCrc)) {
            writeLine("HZSC/1 PROFILE BUNDLE_ERROR\n");
            return;
        }
        config.profileSlot = slot;
        config.profileCrc = profileUploadCrc;
        std::vector<uint8_t>().swap(profileUpload);
        profileReceived = 0;
    }
#ifdef HORIZON_PACKET_LINK
    if (replaceBalance) {
        strcpy(config.walletProfileOperation, token);
        config.walletProfileBalance = balance;
        config.walletProfileOwner = config.meshNode;
        config.walletProfilePending = true;
    }
#endif
    uint8_t previousMasks[HorizonStrings::kRankCount];
    char previousCurrency[HorizonConfig::kWalletCurrencyBytes];
    memcpy(previousMasks, config.rankPermissions, sizeof(previousMasks));
    strcpy(previousCurrency, config.walletCurrency);
    const bool previousEnabled = config.walletEnabled;

    for (size_t i = 0; i < HorizonStrings::kRankCount; ++i)
        config.rankPermissions[i] = static_cast<uint8_t>(masks[i]);
    config.walletEnabled = enabled == '1';
    strcpy(config.walletCurrency, arguments + currencyOffset);
    if (!config.save()) {
        memcpy(config.rankPermissions, previousMasks, sizeof(previousMasks));
        strcpy(config.walletCurrency, previousCurrency);
        config.walletEnabled = previousEnabled;
        config.walletProfilePending = false;
        config.profileSlot = previousSlot;
        config.profileCrc = previousCrc;
        writeLine("HZSC/1 PROFILE SAVE_ERROR\n");
        return;
    }
#ifdef HORIZON_PACKET_LINK
    if (replaceBalance && wallet.open(config.meshNode) != HzWallet::BootResult::Ready) {
        writeLine("HZSC/1 PROFILE RECOVERY_PENDING\n");
        return;
    }
#endif
    writeLine("HZSC/1 PROFILE OK\n");
}

void handleCommand(void)
{
    if (!strcmp(commandLine, "HZSC/1 INFO")) {
        char response[128];
        snprintf(response, sizeof(response), "HZSC/1 INFO panel=%s version=%s node=%08lx\n",
                 servicePanel, serviceVersion,
                 static_cast<unsigned long>(HorizonConfig::instance().meshNode));
        writeLine(response);
        return;
    }
    if (!strncmp(commandLine, "HZSC/1 HZDP_BEGIN ", 18)) {
        profileBegin(commandLine + 18);
        return;
    }
    if (!strncmp(commandLine, "HZSC/1 HZDP_CHUNK ", 18)) {
        profileChunk(commandLine + 18);
        return;
    }
    if (!strncmp(commandLine, "HZSC/1 HZDP_COMMIT ", 19)) {
        const char mode = commandLine[19];
        if ((mode == '0' || mode == '1') && commandLine[20] == ' ')
            applyProfileSettings(commandLine + 21, mode == '1', true);
        else
            writeLine("HZSC/1 PROFILE INVALID\n");
        return;
    }
    if (!strncmp(commandLine, "HZSC/1 PROFILE_BALANCE ", 23)) {
        applyProfileSettings(commandLine + 23, true);
        return;
    }
    if (!strncmp(commandLine, "HZSC/1 PROFILE ", 15)) {
        applyProfileSettings(commandLine + 15);
        return;
    }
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
