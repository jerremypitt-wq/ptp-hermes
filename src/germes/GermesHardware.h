#pragma once
#include "germes_target.h"

// Optional, physically fitted external board. Never infer it from the panel
// name or from a linked driver. Build explicitly with =1 when installed.
#ifndef GERMES_EXTERNAL_MAX17048
#define GERMES_EXTERNAL_MAX17048 0
#endif
#if GERMES_EXTERNAL_MAX17048 != 0 && GERMES_EXTERNAL_MAX17048 != 1
#error "GERMES_EXTERNAL_MAX17048 must be 0 or 1"
#endif
#define GERMES_HAS_EXTERNAL_FUEL ((GERMES_PANEL_35 || GERMES_PANEL_RGB) && GERMES_EXTERNAL_MAX17048)
