#pragma once

#include "provider.h"
#include "source.h"

#include "r3visibility.h"

#include <ase/vector.h>

#include <memory>

namespace r3
{
    /**
     * @brief A square floor at height zero, with grid lines.
     *
     * It reaches @c extent from the origin, with lines every @c cellSize.
     * Colours are linear.
     */
    struct Ground
    {
        float extent = 100.0f;
        float cellSize = 1.0f;
        ase::Vector3f color = ase::Vector3f(0.25f, 0.25f, 0.25f);
        ase::Vector3f lineColor = ase::Vector3f(0.6f, 0.6f, 0.6f);
    };

    /**
     * @brief Draws the ground @p ground reads, with gridMaterial().
     */
    R3_EXPORT std::shared_ptr<Provider const> ground(Source<Ground> ground);
} // namespace r3
