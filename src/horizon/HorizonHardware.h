#pragma once
#include "horizon_target.h"

// The active 3.5-inch and 5-inch profiles probe an external MAX17048 on J13.
#ifndef HORIZON_EXTERNAL_MAX17048
#define HORIZON_EXTERNAL_MAX17048 0
#endif
#if HORIZON_EXTERNAL_MAX17048 != 0 && HORIZON_EXTERNAL_MAX17048 != 1
#error "HORIZON_EXTERNAL_MAX17048 must be 0 or 1"
#endif

#if defined(HORIZON_PACKET_LINK) && (defined(HORIZON_PANEL_35) || defined(HORIZON_PANEL_50)) && HORIZON_EXTERNAL_MAX17048 != 1
#error "Horizon firmware for 3.5 and 5 inches requires MAX17048 support for J13"
#endif

#define HORIZON_HAS_EXTERNAL_FUEL ((HORIZON_PANEL_35 || HORIZON_PANEL_RGB) && HORIZON_EXTERNAL_MAX17048)
