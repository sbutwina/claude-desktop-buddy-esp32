// Presence of this header switches Arduino_GFX's u8g2 font support on (it keys
// off __has_include). The real library's rendering code lives in Arduino_GFX
// itself; the font headers only need this macro.
#pragma once
#include <stdint.h>
#ifndef U8G2_FONT_SECTION
#define U8G2_FONT_SECTION(name)
#endif
