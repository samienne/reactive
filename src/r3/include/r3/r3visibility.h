#pragma once

#include <btl/visibility.h>

#ifdef R3_EXPORT_SYMBOLS
#define R3_EXPORT BTL_EXPORT
#else
#define R3_EXPORT BTL_IMPORT
#endif
