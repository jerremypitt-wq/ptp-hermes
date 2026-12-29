#include "horizon_target.h"
#ifdef HORIZON_UI

#include "horizon/HorizonUsbService.h"
#include "horizon/HorizonActivity.h"
#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
#include "horizon/HorizonDisplay.h"
#endif
#include "horizon/HorizonConfig.h"
#include "horizon/HorizonStrings.h"
#include "horizon/HzDossierProfileMap.h"
#include "horizon/HzWalletDecimal.h"
#include "horizon/HorizonProfileRuntime.h"
#include <array>
#include <string>
#include <vector>
#include <Arduino.h>

#if defined(HORIZON_PANEL_50) || (defined(ARDUINO_USB_MODE) && ARDUINO_USB_MODE == 1)
#ifdef HORIZON_PANEL_50
#include <HardwareSerial.h>
#else
#include <HWCDC.h>
#endif
#include <esp_system.h>
#include <soc/rtc_cntl_reg.h>
#include <soc/soc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef HORIZON_PACKET_LINK
#include "horizon/HzWalletRuntime.h"
#include "horizon/HorizonView.h"
#include "horizon/HorizonFuel.h"
#include "horizon/HorizonUI.h"
#include <esp_app_desc.h>
#include <esp_random.h>
#include "mesh/NodeDB.h"
#if defined(HORIZON_PANEL_50)
#include "SerialConsole.h"
#include <freertos/FreeRTOS.h>
#if !defined(ARDUINO_USB_CDC_ON_BOOT) || ARDUINO_USB_CDC_ON_BOOT != 1 || \
    !defined(ARDUINO_USB_MODE) || ARDUINO_USB_MODE != 1
#error "Horizon 5-inch requires the native USB console to keep UART0 exclusive to HZSC"
#endif
#endif
#endif

namespace {
#ifdef HORIZON_PACKET_LINK
HorizonView *serviceView = nullptr;
#endif
#ifdef HORIZON_PANEL_50
HardwareSerial &serviceUsb = Serial0;
#else
HWCDC serviceUsb;
#endif
char commandLine[512];
bool discardCommand = false;
size_t commandLength = 0;
uint8_t fastPolls = 0; // owned by the TFT task
constexpr unsigned profileRestartDelayMs = 3000;
bool profileRestartPending = false;
uint32_t profileRestartAt = 0;
const char *serviceVersion = "unknown";
const char *servicePanel = "unknown";

void writeLine(const char *line)
{
    serviceUsb.write(reinterpret_cast<const uint8_t *>(line), strlen(line));
    serviceUsb.flush();
}

#if defined(HORIZON_PANEL_50) && defined(HORIZON_PACKET_LINK)
// UART0 has one writer. The console keeps its native USB destination and
// mirrors complete lines to a bounded buffer for UART diagnostic requests.
class UartLogMirror final : public Print {
public:
    static constexpr size_t lineSize = 224;

    UartLogMirror()
    {
        for (size_t i = 0; i < lineCount; ++i) order_[i] = static_cast<uint8_t>(i);
    }

    size_t write(uint8_t byte) override
    {
        return write(&byte, 1);
    }

    size_t write(const uint8_t *data, size_t size) override
    {
        // Native USB can block. Never write it while holding the UART log lock.
        // Bound each critical section even for long diagnostic dumps.
        size_t offset = 0;
        while (offset < size) {
            const size_t count = size - offset < 32 ? size - offset : 32;
            Serial.write(data + offset, count);
            portENTER_CRITICAL(&mutex_);
            for (size_t i = 0; i < count; ++i)
                append(data[offset + i]);
            portEXIT_CRITICAL(&mutex_);
            offset += count;
        }
        return size;
    }

    void losses(uint32_t &lost, uint32_t &cut) {
        portENTER_CRITICAL(&mutex_);
        lost = lost_;
        cut = cut_;
        portEXIT_CRITICAL(&mutex_);
    }

    bool take(char (&line)[lineSize], size_t capacity = lineSize)
    {
        portENTER_CRITICAL(&mutex_);
        const bool available = count_ && length_[order_[0]] <= capacity;
        if (available) {
            const unsigned slot = remove(0);
            memcpy(line, lines_[slot], length_[slot] + 1);
        }
        portEXIT_CRITICAL(&mutex_);
        return available;
    }

private:
    // Move at most 15 slot numbers, never a row of 224-byte strings.
    uint8_t remove(size_t position)
    {
        const uint8_t slot = order_[position];
        --count_;
        memmove(order_ + position, order_ + position + 1, count_ - position);
        order_[count_] = slot;
        return slot;
    }

    void enqueue()
    {
        const bool critical = strstr(partial_, "ERROR") || strstr(partial_, "CRITICAL") ||
            (strstr(partial_, "HZLEDGER ") &&
             (strstr(partial_, "change=credit") || strstr(partial_, "change=debit"))) ||
            (strstr(partial_, "HZWP ") && strstr(partial_, " type=5"));
        if (count_ == lineCount) {
            size_t victim = 0;
            while (victim < count_ && protected_[order_[victim]]) ++victim;
            ++lost_;
            if (victim == count_ && !critical) return;
            remove(victim == count_ ? 0 : victim);
        }
        const unsigned slot = order_[count_++];
        protected_[slot] = critical;
        length_[slot] = static_cast<uint8_t>(used_);
        memcpy(lines_[slot], partial_, used_ + 1);
    }

    void append(uint8_t byte)
    {
        if (byte == '\n') {
            if (used_) {
                partial_[used_] = '\0';
                enqueue();
                if (truncated_) ++cut_;
                truncated_ = false;
                used_ = 0;
            }
        } else if (byte >= 32 || byte == 27) {
            if (used_ + 1 < lineSize) partial_[used_++] = static_cast<char>(byte);
            else truncated_ = true;
        }
    }

    static constexpr size_t lineCount = 16;
    portMUX_TYPE mutex_ = portMUX_INITIALIZER_UNLOCKED;
    char partial_[lineSize]{};
    char lines_[lineCount][lineSize]{};
    static_assert(lineSize <= 256, "log length must fit in one byte");
    uint8_t order_[lineCount]{};
    uint8_t length_[lineCount]{};
    bool protected_[lineCount]{};
    size_t used_ = 0, count_ = 0;
    uint32_t lost_ = 0, cut_ = 0;
    bool truncated_ = false;
};

UartLogMirror uartLog;

bool sendLogFrame(size_t capacity)
{
    char line[UartLogMirror::lineSize];
    char frame[sizeof(line) + 16];
    constexpr size_t overhead = sizeof("HZSC/1 LOG \n") - 1;
    if (capacity <= overhead || !uartLog.take(line, capacity - overhead)) return false;
    const int size = snprintf(frame, sizeof(frame), "HZSC/1 LOG %s\n", line);
    if (size > 0 && static_cast<size_t>(size) < sizeof(frame))
        serviceUsb.write(reinterpret_cast<const uint8_t *>(frame), static_cast<size_t>(size));
    return true;
}

void sendNextLogLine()
{
    sendLogFrame(UartLogMirror::lineSize + 16);
}

void sendLogBatch()
{
    // One normal response, then only complete frames that fit without waiting.
    // An empty queue stays silent, so an idle reader sleeps on its read timeout.
    static constexpr char end[] = "HZSC/1 LOGEND\n";
    // Do not add a new batch on top of a congested TX queue.
    if (serviceUsb.availableForWrite() < 128 || !sendLogFrame(UartLogMirror::lineSize + 16)) return;
    for (unsigned i = 1; i < 4; ++i) {
        const int space = serviceUsb.availableForWrite() - static_cast<int>(sizeof(end) - 1);
        if (space <= 0 || !sendLogFrame(static_cast<size_t>(space))) break;
    }
    serviceUsb.write(reinterpret_cast<const uint8_t *>(end), sizeof(end) - 1);
}

#endif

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

void scheduleRestart(const char *response)
{
    profileRestartPending = true;
    profileRestartAt = millis() + profileRestartDelayMs;
    writeLine(response);
}

#ifdef HORIZON_PACKET_LINK
// Reject before staging a profile or writing the first radio channel.
bool walletChangeAllowed(const char *group)
{
    const auto &config = HorizonConfig::instance();
    const auto result = config.loadFailed() ? HzWallet::Result::StorageUncertain :
                        config.walletProfilePending ? HzWallet::Result::NotReady : HzWallet::runtime().checkReset();
    if (result == HzWallet::Result::Ok) return true;
    char frame[64];
    snprintf(frame, sizeof(frame), "HZSC/1 %s %s\n", group,
             result == HzWallet::Result::NotReady ? "WALLET_BUSY" : "WALLET_STORAGE_ERROR");
    writeLine(frame);
    return false;
}
#endif

// HZSC/1 uses four decimal masks. Stop at the first invalid digit before
// narrowing, and leave the suffix for the enclosing command to validate.
bool parseRankMasks(const char *&cursor, uint8_t (&masks)[HorizonStrings::kRankCount])
{
    static_assert(HorizonStrings::kRankCount == 4, "HZSC/1 expects four ranks");
    for (size_t i = 0; i < HorizonStrings::kRankCount; ++i) {
        if (i && *cursor++ != ',') return false;
        if (*cursor < '0' || *cursor > '9') return false;
        unsigned value = 0;
        do {
            value = value * 10u + static_cast<unsigned>(*cursor++ - '0');
            if (value > HorizonConfig::kKnownRankPermissions) return false;
        } while (*cursor >= '0' && *cursor <= '9');
        masks[i] = static_cast<uint8_t>(value);
    }
    return true;
}

void applyRankMasks(const char *arguments)
{
    uint8_t masks[HorizonStrings::kRankCount]{};
    if (!parseRankMasks(arguments, masks) || *arguments) {
        writeLine("HZSC/1 RIGHTS ERROR\n");
        return;
    }
    auto &config = HorizonConfig::instance();
    uint8_t previous[sizeof(masks)];
    memcpy(previous, config.rankPermissions, sizeof(previous));
    memcpy(config.rankPermissions, masks, sizeof(masks));
    if (!config.save()) {
        memcpy(config.rankPermissions, previous, sizeof(previous));
        writeLine("HZSC/1 RIGHTS SAVE_ERROR\n");
        return;
    }
    writeLine("HZSC/1 RIGHTS OK\n");
}

void applyProfileSettings(const char *arguments, bool installBundle = false)
{
    auto &config = HorizonConfig::instance();
#ifdef HORIZON_PACKET_LINK
    if (config.walletProfilePending &&
        HzWallet::runtime().open(serviceView ? serviceView->getMyNodeNum() : 0) != HzWallet::BootResult::Ready) {
        writeLine("HZSC/1 PROFILE RECOVERY_PENDING\n");
        return;
    }
#endif
    uint8_t masks[HorizonStrings::kRankCount]{};
    char currency[HorizonConfig::kWalletCurrencyBytes]{};
    HorizonConfig::CurrencyForms forms;
    if (!parseRankMasks(arguments, masks) || arguments[0] != ' ' ||
        (arguments[1] != '0' && arguments[1] != '1') || arguments[2] != ' ' ||
        !HorizonConfig::parseCurrency(arguments + 3, currency, forms)) {
        writeLine("HZSC/1 PROFILE INVALID\n");
        return;
    }
    const char enabled = arguments[1];


#ifdef HORIZON_PACKET_LINK
    if (config.walletEnabled && enabled == '0' && !walletChangeAllowed("PROFILE")) return;
#endif
    const auto previousSlot = config.profileSlot;
    const auto previousCrc = config.profileCrc;
    const auto previousProfileTheme = config.profileTheme;
    const auto previousForms = config.currencyForms;
    const auto previousRankId = config.characterRankId;
    const auto previousGroupId = config.characterGroupId;
    if (installBundle) {
        const uint8_t slot = previousSlot == 0 ? 1 : 0;
        if (profileUpload.empty() || profileReceived != profileUpload.size() ||
            !HorizonProfileRuntime::stage(slot, profileUpload.data(), profileReceived, profileUploadCrc)) {
            writeLine("HZSC/1 PROFILE BUNDLE_ERROR\n");
            return;
        }
        // Freeze legacy numeric selections against the old catalog before
        // the new profile assigns meaning to those indices.
        config.characterRankId = HorizonProfileRuntime::characterRankKey();
        config.characterGroupId = HorizonProfileRuntime::characterGroupKey();
        config.profileTheme = 0;
        config.profileSlot = slot;
        config.profileCrc = profileUploadCrc;
        std::vector<uint8_t>().swap(profileUpload);
        profileReceived = 0;
    }
    uint8_t previousMasks[HorizonStrings::kRankCount];
    char previousCurrency[HorizonConfig::kWalletCurrencyBytes];
    memcpy(previousMasks, config.rankPermissions, sizeof(previousMasks));
    strcpy(previousCurrency, config.walletCurrency);
    const bool previousEnabled = config.walletEnabled;

    for (size_t i = 0; i < HorizonStrings::kRankCount; ++i)
        config.rankPermissions[i] = static_cast<uint8_t>(masks[i]);
    config.walletEnabled = enabled == '1';
    strcpy(config.walletCurrency, currency);
    config.currencyForms = forms;
    if (!config.save()) {
        memcpy(config.rankPermissions, previousMasks, sizeof(previousMasks));
        strcpy(config.walletCurrency, previousCurrency);
        config.walletEnabled = previousEnabled;
        config.walletProfilePending = false;
        config.profileSlot = previousSlot;
        config.profileCrc = previousCrc;
        config.profileTheme = previousProfileTheme;
        config.currencyForms = previousForms;
        config.characterRankId = previousRankId;
        config.characterGroupId = previousGroupId;
        writeLine("HZSC/1 PROFILE SAVE_ERROR\n");
        return;
    }
    if (installBundle) scheduleRestart("HZSC/1 PROFILE OK RESTART 3\n");
    else writeLine("HZSC/1 PROFILE OK\n");
}

bool decodeDeviceText(const char *encoded, char (&output)[40], bool allowEmpty)
{
    if (!strcmp(encoded, "-")) {
        output[0] = '\0';
        return allowEmpty;
    }
    const size_t hexLength = strlen(encoded);
    if (!hexLength || hexLength % 2 || hexLength >= sizeof(output) * 2 ||
        strspn(encoded, "0123456789abcdef") != hexLength) return false;
    for (size_t n = 0; n < hexLength; n += 2)
        output[n / 2] = static_cast<char>((hexDigit(encoded[n]) << 4) | hexDigit(encoded[n + 1]));
    output[hexLength / 2] = '\0';
    return HzDossierProfileBundle::utf8(reinterpret_cast<const uint8_t *>(output), hexLength / 2,
                                      sizeof(output) - 1);
}

bool resolveDeviceCatalog(const char *rankKey, const char *groupKey, uint8_t &rank, uint8_t &group)
{
    if (const auto *profile = HorizonProfileRuntime::active()) {
        bool haveRank = false, haveGroup = false;
        for (size_t n = 0; n < profile->rankCount; ++n)
            if (!strcmp(profile->ranks[n].id, rankKey)) {
                rank = profile->ranks[n].legacyIndex;
                haveRank = true;
            }
        for (size_t n = 0; n < profile->groupCount; ++n)
            if (!strcmp(profile->groups[n].id, groupKey)) {
                group = profile->groups[n].legacyIndex;
                haveGroup = true;
            }
        return haveRank && haveGroup;
    }
    const auto catalog = HorizonConfig::instance().legacyHermesGroups ? HzDossierProfileMap::GroupCatalog::Hermes
                                                                    : HzDossierProfileMap::GroupCatalog::Horizon;
    return HzDossierProfileMap::rankKnown(rankKey, rank) &&
           HzDossierProfileMap::groupIndex(groupKey, group, catalog);
}

#ifdef HORIZON_PACKET_LINK
struct RadioChange {
    uint8_t slot = 0;
    uint8_t key = 0xff;
    char name[12]{};
    bool change = false;
};
std::array<RadioChange, 3> pendingChannels{};
std::string pendingDeviceSettings;
uint32_t radioDeadline = 0, radioCheckAt = 0;

bool decodeRadioChange(const char *token, uint8_t slot, RadioChange &change)
{
    const char *separator = strchr(token, ':');
    if (!separator || separator - token > 2 || separator == token) return false;
    change.slot = slot;
    if (separator - token != 1 || token[0] != '-') {
        if (strspn(token, "0123456789") != static_cast<size_t>(separator - token)) return false;
        const unsigned key = strtoul(token, nullptr, 10);
        if (key >= HorizonStrings::kSimpleKeyCount) return false;
        change.key = static_cast<uint8_t>(key);
    }
    char name[40]{};
    if (!decodeDeviceText(separator + 1, name, true) || strlen(name) >= sizeof(change.name))
        return false;
    strcpy(change.name, name);
    change.change = change.key != 0xff || change.name[0] != 0;
    return true;
}

bool radioChangeMatches(const meshtastic_Channel &channel, const RadioChange &change)
{
    if (!channel.has_settings || channel.role == meshtastic_Channel_Role_DISABLED ||
        (change.name[0] && strcmp(channel.settings.name, change.name) != 0))
        return false;
    if (change.key == 0xff) return true;
    if (!change.key) return channel.settings.psk.size == 0;
    return channel.settings.psk.size == 1 && channel.settings.psk.bytes[0] == change.key;
}
#endif

void applyDeviceSettings(const char *arguments)
{
    char rankKey[64] = {}, groupKey[64] = {}, callHex[79] = {}, nameHex[79] = {}, token[33] = {}, amount[21] = {};
    unsigned general = 0, groupChannel = 0, announcements = 0;
    int parsedLength = 0;
    uint8_t rank = 0, group = 0;
    char callsign[40], characterName[40];
    if (sscanf(arguments, "%63s %63s %u,%u,%u %78s %78s %32s %20s%n", rankKey, groupKey,
               &general, &groupChannel, &announcements, callHex, nameHex, token, amount, &parsedLength) != 9 ||
        general > 7 || groupChannel > 7 || announcements > 7 ||
        !decodeDeviceText(callHex, callsign, false) || !decodeDeviceText(nameHex, characterName, true)) {
        writeLine("HZSC/1 DEVICE INVALID\n");
        return;
    }
    if (!resolveDeviceCatalog(rankKey, groupKey, rank, group)) {
        writeLine("HZSC/1 DEVICE CATALOG_MISMATCH\n");
        return;
    }

    auto &config = HorizonConfig::instance();
    const bool replaceBalance = strcmp(amount, "-") != 0;
#ifdef HORIZON_PACKET_LINK
    uint64_t balance = 0;
    const uint32_t localNode = serviceView ? serviceView->getMyNodeNum() : 0;
    auto &wallet = HzWallet::runtime();
    if (config.walletProfilePending && wallet.open(localNode) != HzWallet::BootResult::Ready) {
        writeLine("HZSC/1 DEVICE RECOVERY_PENDING\n");
        return;
    }
    if (replaceBalance) {
        if (strlen(token) != 32 || strspn(token, "0123456789abcdef") != 32 ||
            !HzWallet::parseDecimal(amount, balance) || balance > INT64_MAX) {
            writeLine("HZSC/1 DEVICE INVALID\n");
            return;
        }
        const auto opened = wallet.open(localNode);
        if (opened != HzWallet::BootResult::Ready) {
            writeLine(opened == HzWallet::BootResult::OwnerMismatch ? "HZSC/1 DEVICE WALLET_OWNER_MISMATCH\n" :
                      opened == HzWallet::BootResult::NoOwner ? "HZSC/1 DEVICE WALLET_NO_ID\n" :
                      "HZSC/1 DEVICE WALLET_STORAGE_ERROR\n");
            return;
        }
        HzWallet::TxId id{};
        for (size_t i = 0; i < sizeof(id.bytes); ++i)
            id.bytes[i] = static_cast<uint8_t>((hexDigit(token[2 * i]) << 4) | hexDigit(token[2 * i + 1]));
        const auto status = wallet.ledger().checkProfileBalance(id, balance);
        if (status == HzWallet::Result::Duplicate) {
            scheduleRestart("HZSC/1 DEVICE OK RESTART 3\n");
            return;
        }
        if (status != HzWallet::Result::Ok) {
            writeLine(status == HzWallet::Result::NotReady ? "HZSC/1 DEVICE WALLET_BUSY\n" :
                      status == HzWallet::Result::Full ? "HZSC/1 DEVICE WALLET_FULL\n" :
                      "HZSC/1 DEVICE WALLET_REJECTED\n");
            return;
        }
    }
#else
    if (replaceBalance) {
        writeLine("HZSC/1 DEVICE WALLET_UNAVAILABLE\n");
        return;
    }
#endif
#ifdef HORIZON_PACKET_LINK
    const bool switchingChannel = general != config.generalCh;
    if (switchingChannel && !walletChangeAllowed("DEVICE")) return;
#endif
    if (arguments[parsedLength]) {
#ifdef HORIZON_PACKET_LINK
        const char *radio = arguments + parsedLength;
        char tokens[3][27]{};
        int end = 0;
        const std::array<unsigned, 3> slots{general, groupChannel, announcements};
        std::array<RadioChange, 3> changes{};
        if (*radio != ' ' || sscanf(radio, " %26s %26s %26s%n", tokens[0], tokens[1], tokens[2], &end) != 3 ||
            radio[end] || !groupChannel || !announcements || general == groupChannel ||
            general == announcements || groupChannel == announcements) {
            writeLine("HZSC/1 DEVICE INVALID\n");
            return;
        }
        bool changesNeeded = false;
        for (size_t i = 0; i < changes.size(); ++i) {
            auto &change = changes[i];
            if (!decodeRadioChange(tokens[i], slots[i], change)) {
                writeLine("HZSC/1 DEVICE INVALID\n");
                return;
            }
            if (!change.change) continue;
            const auto *channel = serviceView ? serviceView->radioChannel(change.slot) : nullptr;
            if (!channel) {
                writeLine("HZSC/1 DEVICE RADIO_NOT_READY\n");
                return;
            }
            changesNeeded = true;
        }
        if (changesNeeded) {
            if (!switchingChannel && changes[0].change && !walletChangeAllowed("DEVICE")) return;
            for (const auto &change : changes)
                if (change.change && !serviceView->applyChannelSettings(
                        change.slot, change.name[0] ? change.name : nullptr, change.key)) {
                    writeLine("HZSC/1 DEVICE RADIO_REJECTED\n");
                    return;
                }
            pendingChannels = changes;
            pendingDeviceSettings.assign(arguments, parsedLength);
            radioCheckAt = millis() + 150;
            radioDeadline = millis() + 4000;
            return;
        }
#else
        writeLine("HZSC/1 DEVICE RADIO_NOT_READY\n");
        return;
#endif
    }
    const bool previousMeshOwnerManaged = config.meshOwnerManaged;
    const uint8_t previousRank = config.rank, previousGroup = config.group;
    const auto previousRankId = config.characterRankId;
    const auto previousGroupId = config.characterGroupId;
    const uint8_t previousGeneral = config.generalCh, previousGroupChannel = config.groupCh;
    const uint8_t previousAnnouncements = config.announceCh;
    char previousCallsign[sizeof(config.callsign)], previousName[sizeof(config.charName)];
    strcpy(previousCallsign, config.callsign);
    strcpy(previousName, config.charName);
    config.rank = rank;
    config.group = group;
    config.characterRankId = rankKey;
    config.characterGroupId = groupKey;
    config.generalCh = static_cast<uint8_t>(general);
    config.groupCh = static_cast<uint8_t>(groupChannel);
    config.announceCh = static_cast<uint8_t>(announcements);
    config.meshOwnerManaged = true;
    strcpy(config.callsign, callsign);
    strcpy(config.charName, characterName);
#ifdef HORIZON_PACKET_LINK
    if (replaceBalance) {
        strcpy(config.walletProfileOperation, token);
        config.walletProfileBalance = balance;
        config.walletProfileOwner = wallet.ledger().state().owner;
        config.walletProfilePending = true;
    }
#endif
    if (!config.save()) {
        config.meshOwnerManaged = previousMeshOwnerManaged;
        config.rank = previousRank;
        config.group = previousGroup;
        config.characterRankId = previousRankId;
        config.characterGroupId = previousGroupId;
        config.generalCh = previousGeneral;
        config.groupCh = previousGroupChannel;
        config.announceCh = previousAnnouncements;
        strcpy(config.callsign, previousCallsign);
        strcpy(config.charName, previousName);
        config.walletProfilePending = false;
        writeLine("HZSC/1 DEVICE SAVE_ERROR\n");
        return;
    }
#ifdef HORIZON_PACKET_LINK
    if (serviceView) serviceView->refreshGroupContacts();
    if (replaceBalance && wallet.open(localNode) != HzWallet::BootResult::Ready) {
        writeLine("HZSC/1 DEVICE RECOVERY_PENDING\n");
        return;
    }
#endif
    if (serviceView) serviceView->syncDossierOwner();
    scheduleRestart("HZSC/1 DEVICE OK RESTART 3\n");
}

#ifdef HORIZON_PACKET_LINK
void pollDeviceChannels()
{
    if (pendingDeviceSettings.empty()) return;
    const auto now = millis();
    if (static_cast<int32_t>(now - radioCheckAt) < 0) return;
    radioCheckAt = now + 150;
    meshtastic_ChannelFile saved{};
    bool confirmed = nodeDB && nodeDB->loadProto(channelFileName, meshtastic_ChannelFile_size, sizeof(saved),
                                                &meshtastic_ChannelFile_msg, &saved) == LoadFileResult::LOAD_SUCCESS;
    for (const auto &change : pendingChannels)
        if (change.change)
            confirmed = confirmed && change.slot < saved.channels_count &&
                        radioChangeMatches(saved.channels[change.slot], change);
    if (confirmed) {
        const auto base = std::move(pendingDeviceSettings);
        pendingDeviceSettings.clear();
        applyDeviceSettings(base.c_str());
    } else if (static_cast<int32_t>(now - radioDeadline) >= 0) {
        pendingDeviceSettings.clear();
        writeLine("HZSC/1 DEVICE RADIO_UNCONFIRMED\n");
    }
}
#endif

void sendDeviceSettings()
{
    const auto &settings = HorizonConfig::instance();
    const auto encode = [](const char *value) {
        if (!*value) return std::string("-");
        constexpr char hex[] = "0123456789abcdef";
        std::string result;
        for (const auto *byte = reinterpret_cast<const uint8_t *>(value); *byte; ++byte) {
            result += hex[*byte >> 4];
            result += hex[*byte & 15];
        }
        return result;
    };
    const auto rank = HorizonProfileRuntime::characterRankKey();
    const auto group = HorizonProfileRuntime::characterGroupKey();
    const auto callsign = encode(settings.callsign);
    const auto name = encode(settings.charName);
    const char *balance = "-";
#ifdef HORIZON_PACKET_LINK
    char digits[21];
    const auto &ledger = HzWallet::runtime().ledger();
    // Readback must not initialize a wallet, resume a write, or bind an address.
    if (settings.walletEnabled && !settings.walletProfilePending && serviceView && ledger.ready() &&
        ledger.state().activeRadioNode() == serviceView->getMyNodeNum())
        balance = HzWallet::decimalText(ledger.state().balance, digits);
#endif
    char reply[384];
    const int size = snprintf(reply, sizeof(reply), "HZSC/1 DEVICE_DATA %s %s %u,%u,%u %s %s %s\n",
                              rank.empty() ? "-" : rank.c_str(), group.empty() ? "-" : group.c_str(),
                              unsigned(settings.generalCh), unsigned(settings.groupCh), unsigned(settings.announceCh),
                              callsign.c_str(), name.c_str(), balance);
    if (size > 0 && static_cast<size_t>(size) < sizeof(reply))
        writeLine(reply);
}

#ifdef HORIZON_PACKET_LINK
// On-demand snapshot. No file I/O, PINs, user text, node IDs or wallet amounts.
// This runs on the UI thread, not inside the UART mirror critical section.
uint32_t diagnosticRun()
{
    static const uint32_t run = esp_random();
    return run;
}

void diagnosticSnapshot()
{
    const uint32_t run = diagnosticRun();
    const uint32_t tick = millis();
    uint32_t lost = 0, cut = 0;
#ifdef HORIZON_PANEL_50
    uartLog.losses(lost, cut);
#endif
    const auto *ui = serviceView ? serviceView->getUI() : nullptr;
    char response[352];
    const int size = snprintf(response, sizeof(response),
        "HZSC/1 DIAG run=%08x t=%u panel=%s version=%s reset=%u screen=%u gap=%u radio=%u config=%u "
        "heap=%u min=%u psram=%u lost=%u cut=%u\n",
        (unsigned)run, (unsigned)tick, servicePanel, serviceVersion, (unsigned)esp_reset_reason(),
        ui ? ui->diagnosticScreen() : 255u, ui ? (unsigned)ui->diagnosticMaxGap() : 0u,
        (unsigned)(serviceView && serviceView->radioConnected()), (unsigned)!HorizonConfig::instance().loadFailed(),
        (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(), (unsigned)ESP.getFreePsram(),
        (unsigned)lost, (unsigned)cut);
    if (size > 0 && static_cast<size_t>(size) < sizeof(response)) writeLine(response);
    if (const auto *desc = esp_app_get_description()) {
        static constexpr char hex[] = "0123456789abcdef";
        char digest[65]{};
        static_assert(sizeof(desc->app_elf_sha256) == 32, "ELF fingerprint size");
        for (size_t i = 0; i < 32; ++i) {
            digest[i * 2] = hex[desc->app_elf_sha256[i] >> 4];
            digest[i * 2 + 1] = hex[desc->app_elf_sha256[i] & 15];
        }
        snprintf(response, sizeof(response), "HZSC/1 ELF run=%08x ELF file SHA256: %s\n", (unsigned)run, digest);
        writeLine(response);
    }
    if (serviceView) {
        const auto &timer = serviceView->deviceRuntime();
        const int length = snprintf(response, sizeof(response),
            "HZSC/1 UPTIME run=%08x seconds=%u i2c=%u failed=%u blocked=%u\n",
            unsigned(run), unsigned(timer.seconds(millis())), unsigned(HorizonFuel::instance().readErrors()),
            unsigned(timer.saveFailed), unsigned(timer.persistenceBlocked));
        if (length > 0 && static_cast<size_t>(length) < sizeof(response)) writeLine(response);
        const auto &c = horizonActivity();
        const int n = snprintf(response, sizeof(response),
            "HZSC/1 IDLE run=%08x t=%u loops=%u sleep=%u touch=%u wake=%u bat=%u clock=%u dir=%u same=%u presence=%u\n",
            unsigned(run), unsigned(tick), unsigned(c.loops), unsigned(c.sleepLoops), unsigned(c.sleepTouch),
            unsigned(c.wakes), unsigned(c.batteryPolls), unsigned(c.clockWrites), unsigned(c.directoryWrites),
            unsigned(c.unchanged), unsigned(c.presenceAccepted));
        if (n > 0 && static_cast<size_t>(n) < sizeof(response)) writeLine(response);
    }
}
#endif

void handleCommand(void)
{
#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
    if (!strcmp(commandLine, "HZSC/1 SCREEN") || !strncmp(commandLine, "HZSC/1 SCREEN ", 14)) {
        if (commandLine[13]) {
            const char *arg = commandLine + 14;
            HzDisplay35::Mode mode;
            if (!strcmp(arg, "base")) mode = HzDisplay35::Base;
            else if (!strcmp(arg, "fast")) mode = HzDisplay35::Fast;
            else if (!strcmp(arg, "dma")) mode = HzDisplay35::Dma;
            else if (!strcmp(arg, "spi")) mode = HzDisplay35::Spi;
            else { writeLine("HZSC/1 ERROR SCREEN_MODE\n"); return; }
            const auto *ui = serviceView ? serviceView->getUI() : nullptr;
            if (!ui || !ui->displayTrialAllowed() || !horizonDisplayTrial(mode)) {
                writeLine("HZSC/1 ERROR SCREEN_BUSY\n");
                return;
            }
        }
        char response[352];
        if (hzDisplay35().report(response, sizeof(response), diagnosticRun(), millis())) writeLine(response);
        return;
    }
#endif
#ifdef HORIZON_PACKET_LINK
    if (!strcmp(commandLine, "HZSC/1 DIAG")) {
        diagnosticSnapshot();
        return;
    }
#endif
#if defined(HORIZON_PANEL_50) && defined(HORIZON_PACKET_LINK)
    if (!strcmp(commandLine, "HZSC/1 LOG 4")) {
        sendLogBatch();
        return;
    }
    if (!strcmp(commandLine, "HZSC/1 LOG")) {
        sendNextLogLine();
        return;
    }
#endif
#ifdef HORIZON_PACKET_LINK
    if (!pendingDeviceSettings.empty()) return;
#endif
    if (!strcmp(commandLine, "HZSC/1 INFO")) {
        const auto &settings = HorizonConfig::instance();
        const auto *installed = HorizonProfileRuntime::active();
        const char *profile = installed ? installed->profileId :
                              settings.legacyHermesGroups ? "builtin.hermes" : "builtin.horizon";
        uint32_t node = settings.meshNode;
        char key[65]{};
#ifdef HORIZON_PACKET_LINK
        node = nodeDB ? nodeDB->getNodeNum() : 0;
        const auto &publicKey = config.security.public_key;
        if (node && node != UINT32_MAX && publicKey.size == 32) {
            constexpr char hex[] = "0123456789abcdef";
            for (size_t i = 0; i < publicKey.size; ++i) {
                key[2 * i] = hex[publicKey.bytes[i] >> 4];
                key[2 * i + 1] = hex[publicKey.bytes[i] & 15];
            }
        }
#endif
        char response[256];
        snprintf(response, sizeof(response), "HZSC/1 INFO panel=%s version=%s node=%08lx profile=%s%s%s\n",
                 servicePanel, serviceVersion, static_cast<unsigned long>(node),
                 profile, key[0] ? " mesh_key=" : "", key);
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
        if (mode == '0' && commandLine[20] == ' ')
            applyProfileSettings(commandLine + 21, true);
        else if (mode == '1')
            writeLine("HZSC/1 PROFILE USE_DEVICE\n");
        else
            writeLine("HZSC/1 PROFILE INVALID\n");
        return;
    }
    if (!strncmp(commandLine, "HZSC/1 PROFILE_BALANCE ", 23)) {
        writeLine("HZSC/1 PROFILE USE_DEVICE\n");
        return;
    }
    if (!strcmp(commandLine, "HZSC/1 DEVICE_READ")) {
        sendDeviceSettings();
        return;
    }
    if (!strncmp(commandLine, "HZSC/1 DEVICE_COMMIT ", 21)) {
        applyDeviceSettings(commandLine + 21);
        return;
    }
    if (!strncmp(commandLine, "HZSC/1 PROFILE ", 15)) {
        applyProfileSettings(commandLine + 15);
        return;
    }
    if (!strncmp(commandLine, "HZSC/1 RIGHTS ", 14)) {
        applyRankMasks(commandLine + 14);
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
#ifdef HORIZON_PACKET_LINK
        if ((config.walletProfilePending || (config.walletEnabled && value[0] == '0')) &&
            !walletChangeAllowed("WALLET")) return;
#endif
        const bool previousEnabled = config.walletEnabled;
        char previousCurrency[HorizonConfig::kWalletCurrencyBytes];
        strcpy(previousCurrency, config.walletCurrency);
        config.walletEnabled = value[0] == '1';
        const auto previousForms = config.currencyForms;
        if (value[1]) {
            strcpy(config.walletCurrency, value + 2);
            config.currencyForms = {};
        }
        if (!config.save()) {
            config.walletEnabled = previousEnabled;
            strcpy(config.walletCurrency, previousCurrency);
            config.currencyForms = previousForms;
            writeLine("HZSC/1 WALLET SAVE_ERROR\n");
        } else {
            writeLine("HZSC/1 WALLET OK\n");
        }
        return;
    }
    if (!strcmp(commandLine, "HZSC/1 BOOT")) {
        // Ответ должен уйти до перезапуска, иначе ПК не успеет закрыть COM-порт.
#ifdef HORIZON_PACKET_LINK
        if (serviceView) serviceView->deviceRuntime().save(millis());
#endif
        writeLine("HZSC/1 READY\n");
        delay(120);
        // Preserve the other RTC options while requesting ROM download mode.
        REG_SET_BIT(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
        esp_restart();
    }
}

} // namespace

namespace HorizonUsbService {
void begin(const char *firmwareVersion, const char *panelId, HorizonView *view)
{
#ifdef HORIZON_PACKET_LINK
    serviceView = view;
#else
    (void)view;
#endif
    serviceVersion = firmwareVersion && *firmwareVersion ? firmwareVersion : "unknown";
    servicePanel = panelId && *panelId ? panelId : "unknown";
    serviceUsb.setRxBufferSize(512);
#ifdef HORIZON_PANEL_50
    serviceUsb.setTxBufferSize(512);
    serviceUsb.begin(115200, SERIAL_8N1, 44, 43);
#ifdef HORIZON_PACKET_LINK
    if (console) console->setDestination(&uartLog);
#endif
#else
    serviceUsb.setTxBufferSize(256);
    serviceUsb.begin(115200);
#endif
}

uint32_t profileRestartSeconds()
{
    if (!profileRestartPending) return 0;
    const auto remaining = static_cast<int32_t>(profileRestartAt - millis());
    return remaining > 0 ? (remaining + 999) / 1000 : 1;
}

bool recentInput()
{
    return fastPolls != 0;
}

void poll(void)
{
#if defined(HORIZON_PANEL_35) && defined(HORIZON_PACKET_LINK)
    if (hzDisplay35().boosted() && hzDisplay35().expired(millis()))
        horizonDisplayTrial(HzDisplay35::Fast);
#endif
    if (fastPolls) --fastPolls;
#ifdef HORIZON_PACKET_LINK
    pollDeviceChannels();
#endif
    if (profileRestartPending) {
        if (static_cast<int32_t>(millis() - profileRestartAt) >= 0) {
#ifdef HORIZON_PACKET_LINK
            if (serviceView) serviceView->deviceRuntime().save(millis());
#endif
            esp_restart();
        }
        return;
    }
    while (!profileRestartPending && serviceUsb.available() > 0) {
        const int value = serviceUsb.read();
        if (value < 0)
            break;
        // Keep the 5 ms cadence between requests during a USB transfer.
        fastPolls = 50;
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
void begin(const char *, const char *, HorizonView *) {}
void poll(void) {}
bool recentInput() { return false; }
uint32_t profileRestartSeconds() { return 0; }
}
#endif
#endif
