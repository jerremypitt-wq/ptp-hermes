#include "germes_target.h"
#ifdef GERMES_UI

#include "germes/GermesUsbService.h"
#include "germes/GermesConfig.h"
#include "germes/GermesAtomicFile.h"
#include "germes/HzDossierProfileRuntime.h"
#include "germes/HzUsbServiceProtocol.h"
#include "germes/HzUsbServiceCommands.h"
#include <Arduino.h>

#if defined(ARDUINO_USB_MODE) && ARDUINO_USB_MODE == 1
#include <HWCDC.h>
#include <esp_system.h>
#include <soc/rtc_cntl_reg.h>
#include <soc/soc.h>

namespace {
using namespace HzUsbServiceProtocol;
using namespace HzUsbServiceCommands;

HWCDC serviceUsb;
Parser serviceParser;
Context serviceContext;
Frame incomingFrame;
Frame responseFrame;
Result commandResult;
uint8_t responseWire[MAX_FRAME_SIZE];

void sendResponse()
{
    const size_t length = encode(responseFrame, responseWire, sizeof(responseWire));
    if (!length)
        return;
    serviceUsb.write(responseWire, length);
    serviceUsb.flush();
}

void handleRequest(const Frame &request)
{
    serviceContext.uptimeMs = millis();
    serviceContext.freeHeap = ESP.getFreeHeap();

    if (!dispatch(request, responseFrame, serviceContext, commandResult))
        return;

    if (commandResult.applyProfileBundle) {
        GermesAtomicFile::CheckedTemp profileFile("/horizon.profile");
        const size_t size = serviceContext.profileExpectedSize;
        const bool stored = profileFile.write(serviceContext.profileBytes, size) &&
                            profileFile.beginVerify() &&
                            profileFile.compare(serviceContext.profileBytes, size) &&
                            profileFile.commit();
        bool activated = stored && HzDossierProfileRuntime::load();
        if (activated) {
            GermesConfig &config = GermesConfig::instance();
            bool selectionChanged = false;
            if (!HzDossierProfileRuntime::rankLabel(config.rank)) {
                config.rank = HzDossierProfileRuntime::defaultRankIndex();
                selectionChanged = true;
            }
            if (!HzDossierProfileRuntime::groupLabel(config.group)) {
                config.group = HzDossierProfileRuntime::defaultGroupIndex();
                selectionChanged = true;
            }
            if (selectionChanged && !config.save())
                activated = false;
        }
        if (activated) {
            finishProfileCommit(serviceContext, true);
        } else {
            setStatus(responseFrame, STATUS_STORAGE_ERROR);
        }
    }

    if (commandResult.writeRankPermissions) {
        if (GermesStrings::kRankCount != 4) {
            setStatus(responseFrame, STATUS_BAD_REQUEST);
        } else {
            GermesConfig &config = GermesConfig::instance();
            uint8_t previous[4];
            for (uint8_t i = 0; i < 4; ++i) {
                previous[i] = config.rankPermissions[i];
                config.rankPermissions[i] = commandResult.rankPermissions[i];
            }
            if (!config.save()) {
                // save() preserves the old file atomically; keep RAM consistent
                // with that file when storage reports failure.
                for (uint8_t i = 0; i < 4; ++i)
                    config.rankPermissions[i] = previous[i];
                setStatus(responseFrame, STATUS_STORAGE_ERROR);
            }
        }
    }

    sendResponse();

    if (commandResult.enterRomBoot) {
        // The correlated response must be on USB before the ROM reset request.
        delay(120);
        REG_SET_BIT(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
        esp_restart();
    }
}

} // namespace

namespace GermesUsbService {
void begin(const char *firmwareVersion, const char *panelId)
{
    serviceContext.version = firmwareVersion && *firmwareVersion ? firmwareVersion : "unknown";
    serviceContext.panel = panelId && *panelId ? panelId : "unknown";
    serviceContext.uptimeMs = millis();
    serviceContext.freeHeap = ESP.getFreeHeap();
    serviceContext.negotiated = false;
    serviceParser.reset();

    serviceUsb.setRxBufferSize(256);
    serviceUsb.setTxBufferSize(256);
    serviceUsb.begin(115200);
}

void poll(void)
{
    while (serviceUsb.available() > 0) {
        const int value = serviceUsb.read();
        if (value < 0)
            break;
        if (serviceParser.feed(static_cast<uint8_t>(value), incomingFrame))
            handleRequest(incomingFrame);
    }
}
} // namespace GermesUsbService

#else
namespace GermesUsbService {
void begin(const char *, const char *) {}
void poll(void) {}
}
#endif
#endif
