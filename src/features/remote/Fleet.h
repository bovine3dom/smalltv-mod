#pragma once
#include "Settings.h"

#ifdef SMALLTV_C2_SDC2
void fleetService(Settings& s, bool safeMode);
const char* fleetStatus();
#endif
