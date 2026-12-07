#pragma once

#include "provider.h"
#include "source.h"

#include "r3visibility.h"

#include <ase/vector.h>

#include <Eigen/Geometry>

#include <memory>
#include <vector>

namespace r3
{
    /**
     * @brief A box placed in the world.
     *
     * It has the extents @c size, turned by @c rotation about its
     * @c center. @c color is linear.
     */
    struct Box
    {
        ase::Vector3f center = ase::Vector3f::Zero();
        ase::Vector3f size = ase::Vector3f::Ones();
        Eigen::Quaternionf rotation = Eigen::Quaternionf::Identity();
        ase::Vector3f color = ase::Vector3f(0.8f, 0.8f, 0.8f);
    };

    /**
     * @brief Draws the boxes @p boxes reads, with litMaterial().
     */
    R3_EXPORT std::shared_ptr<Provider const> boxes(
            Source<std::vector<Box>> boxes);
} // namespace r3
