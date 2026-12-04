#pragma once

#include <btl/visibility.h>

#ifdef R3UI_EXPORT_SYMBOLS
#define R3UI_EXPORT BTL_EXPORT
#else
#define R3UI_EXPORT BTL_IMPORT
#endif
