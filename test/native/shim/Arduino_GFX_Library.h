// Host replacement for Arduino_GFX_Library.h: the real library header pulls in
// ~40 hardware databus/panel headers. The UI only needs the core drawing API,
// so include just that and compile the real Arduino_GFX.cpp / Arduino_Canvas.cpp.
#pragma once
#include "Arduino_DataBus.h"
#include "Arduino_GFX.h"
#include "canvas/Arduino_Canvas.h"
