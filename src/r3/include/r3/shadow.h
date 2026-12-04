#pragma once

#include "provider.h"
#include "source.h"

#include "r3visibility.h"

#include <ase/matrix.h>
#include <ase/vector.h>

#include <memory>

namespace r3
{
    /**
     * @brief A shadow flattened onto the horizontal plane y = @c height.
     *
     * @c lightDirection points towards the light, which is infinitely far
     * away. @c color is linear and drawn at the opacity @c color.w. The
     * default height is 2 mm above a floor at y = 0.
     */
    struct FlatShadow
    {
        ase::Vector3f lightDirection = ase::Vector3f(0.4f, 0.8f, 0.45f);
        float height = 0.002f;
        ase::Vector4f color = ase::Vector4f(0.0f, 0.0f, 0.0f, 0.35f);
    };

    /**
     * @brief The matrix that moves each point along @p lightDirection onto
     * the plane y = @p height.
     *
     * @p lightDirection must point upwards (positive y).
     */
    R3_EXPORT ase::Matrix4f flatShadowMatrix(
            ase::Vector3f const& lightDirection,
            float height);

    /**
     * @brief Draws the opaque items of @p casters flattened by
     * flatShadowMatrix() and blended in the colour of the shadow
     * @p shadow reads.
     *
     * Each item keeps its mesh and its material's vertex body. Blended
     * items cast nothing. Nothing is drawn unless the normalized light
     * direction has a y of at least 0.001.
     */
    R3_EXPORT std::shared_ptr<Provider const> flatShadow(
            ProviderList casters,
            Source<FlatShadow> shadow);
} // namespace r3
