#pragma once

#include "drawlist.h"
#include "provider.h"
#include "source.h"

#include "r3visibility.h"

#include <ase/vector.h>

#include <memory>
#include <vector>

namespace r3
{
    /**
     * @brief A debug mark: a line from @c a to @c b, or a point at @c a.
     *
     * A line is a square bar @c width thick; a point is a diamond
     * @c width across. Marks are unlit, in the linear colour @c color.
     */
    struct Mark
    {
        enum class Kind
        {
            Line,
            Point,
        };

        Kind kind = Kind::Point;
        ase::Vector3f a = ase::Vector3f::Zero();
        ase::Vector3f b = ase::Vector3f::Zero();
        float width = 0.02f;
        ase::Vector3f color = ase::Vector3f(1.0f, 1.0f, 1.0f);
    };

    /**
     * @brief The values unlitMaterial() draws @p mark with.
     *
     * The model maps boneMesh() onto a line and markerMesh() onto a point.
     */
    R3_EXPORT ObjectData markObject(Mark const& mark);

    /**
     * @brief Draws the marks @p marks reads, with unlitMaterial().
     *
     * Marks are depth tested like any opaque surface.
     */
    R3_EXPORT std::shared_ptr<Provider const> marks(
            Source<std::vector<Mark>> marks);
} // namespace r3
