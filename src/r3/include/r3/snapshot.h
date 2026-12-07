#pragma once

#include "source.h"

#include "r3visibility.h"

#include <ase/readback.h>
#include <ase/vector.h>

#include <stdexcept>
#include <string>

namespace ase
{
    class RenderContext;
}

namespace r3
{
    class Pass;

    /**
     * @brief Thrown by snapshot() when no pixels arrive within ten seconds.
     *
     * The render thread may be hung and the context is unusable: exit
     * without releasing the pass or destroying the context.
     */
    class SnapshotTimeout : public std::runtime_error
    {
    public:
        using std::runtime_error::runtime_error;
    };

    /**
     * @brief Renders one frame of @p pass at @p time into a new offscreen
     * target of @p size pixels and reads it back.
     *
     * Blocks until the pixels arrive. The target is sRGB with a 16-bit
     * depth buffer, as a render view's. Throws ase::ReadbackFailure, or
     * SnapshotTimeout; a timed out snapshot leaks its target.
     */
    R3_EXPORT ase::ReadbackImage snapshot(
            ase::RenderContext& context,
            Pass& pass,
            ase::Vector2i size,
            Time time);

    /**
     * @brief Writes the colour of @p image to @p path as a binary PPM.
     *
     * Alpha is dropped. Throws std::runtime_error when the file cannot be
     * written.
     */
    R3_EXPORT void writePpm(
            std::string const& path,
            ase::ReadbackImage const& image);

    /**
     * @brief The 8-bit sRGB encoding of the linear channel @p linear,
     * clamped to [0, 1]; NaN encodes as 0.
     */
    R3_EXPORT int linearToSrgb8(float linear);
} // namespace r3
