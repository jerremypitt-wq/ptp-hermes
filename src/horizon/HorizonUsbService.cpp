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

void applyProfileSettings(const char *arguments)
{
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

    auto &config = HorizonConfig::instance();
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
        writeLine("HZSC/1 PROFILE SAVE_ERROR\n");
        return;
    }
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
