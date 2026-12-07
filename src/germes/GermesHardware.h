#pragma once
#include "germes_target.h"

// MAX17048 is physically fitted on J13 in the 3.5-inch firmware profile.
// Standalone and RGB builds may still opt in explicitly via build flags.
#ifndef GERMES_EXTERNAL_MAX17048
#define GERMES_EXTERNAL_MAX17048 0
#endif
#if GERMES_EXTERNAL_MAX17048 != 0 && GERMES_EXTERNAL_MAX17048 != 1
#error "GERMES_EXTERNAL_MAX17048 must be 0 or 1"
#endif

// Do not allow a 3.5-inch firmware image to silently compile the fuel gauge
// out again. The firmware target header sets this to 1 for that profile.
#if defined(GERMES_PACKET_LINK) && defined(GERMES_PANEL_35) && GERMES_EXTERNAL_MAX17048 != 1
#error "Germes 3.5 firmware requires MAX17048 support for J13"
#endif

#define GERMES_HAS_EXTERNAL_FUEL ((GERMES_PANEL_35 || GERMES_PANEL_RGB) && GERMES_EXTERNAL_MAX17048)
