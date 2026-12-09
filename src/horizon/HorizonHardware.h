#pragma once
#include "horizon_target.h"

// MAX17048 is physically fitted on J13 in the 3.5-inch firmware profile.
// Standalone and RGB builds may still opt in explicitly via build flags.
#ifndef HORIZON_EXTERNAL_MAX17048
#define HORIZON_EXTERNAL_MAX17048 0
#endif
#if HORIZON_EXTERNAL_MAX17048 != 0 && HORIZON_EXTERNAL_MAX17048 != 1
#error "HORIZON_EXTERNAL_MAX17048 must be 0 or 1"
#endif

// Do not allow a 3.5-inch firmware image to silently compile the fuel gauge
// out again. The firmware target header sets this to 1 for that profile.
#if defined(HORIZON_PACKET_LINK) && defined(HORIZON_PANEL_35) && HORIZON_EXTERNAL_MAX17048 != 1
#error "Horizon 3.5 firmware requires MAX17048 support for J13"
#endif

#define HORIZON_HAS_EXTERNAL_FUEL ((HORIZON_PANEL_35 || HORIZON_PANEL_RGB) && HORIZON_EXTERNAL_MAX17048)
