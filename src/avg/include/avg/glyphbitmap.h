#pragma once

#include "avgvisibility.h"

#include <cstdint>
#include <ostream>
#include <vector>

namespace avg
{
    struct AVG_EXPORT GlyphBitmap
    {
        /**
         * @brief Width in pixels; zero for a blank glyph.
         */
        int width = 0;

        /**
         * @brief Height in pixels; zero for a blank glyph.
         */
        int height = 0;

        /**
         * @brief Pixels from the pen origin right to the bitmap's left
         * column.
         */
        int bearingX = 0;

        /**
         * @brief Pixels from the baseline up to the bitmap's top row.
         */
        int bearingY = 0;

        /**
         * @brief One byte per pixel, 0 to 255, rows top to bottom and
         * width pixels each.
         */
        std::vector<uint8_t> coverage;
    };

    inline std::ostream& operator<<(std::ostream& stream,
            GlyphBitmap const& b)
    {
        return stream
            << "GlyphBitmap{"
            << "size:{" << b.width << "," << b.height << "}, "
            << "bearing:{" << b.bearingX << "," << b.bearingY << "}"
            << "}";
    }
}
