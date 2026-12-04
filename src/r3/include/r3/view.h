#pragma once

#include "r3visibility.h"

#include <ase/matrix.h>
#include <ase/vector.h>

#include <optional>

namespace r3
{
    /**
     * @brief A perspective camera looking from @c position at @c target.
     *
     * @c fovY is the vertical field of view in radians; @c zNear and
     * @c zFar bound the visible depth.
     */
    struct Camera
    {
        ase::Vector3f position = ase::Vector3f(0.0f, 2.0f, 8.0f);
        ase::Vector3f target = ase::Vector3f(0.0f, 0.0f, 0.0f);
        ase::Vector3f up = ase::Vector3f(0.0f, 1.0f, 0.0f);
        float fovY = 0.8f;
        float zNear = 0.5f;
        float zFar = 200.0f;
    };

    /**
     * @brief What one pass renders from: the camera matrices, the eye in
     * world space and the target's pixel size.
     */
    struct View
    {
        ase::Matrix4f view = ase::Matrix4f::Identity();
        ase::Matrix4f projection = ase::Matrix4f::Identity();
        ase::Vector3f eye = ase::Vector3f::Zero();
        ase::Vector2i size = ase::Vector2i::Zero();
    };

    /**
     * @brief A right-handed projection into OpenGL clip space, looking
     * down -z.
     *
     * An @p aspect that is not positive and finite is taken as 1.
     */
    R3_EXPORT ase::Matrix4f perspective(
            float fovY,
            float aspect,
            float zNear,
            float zFar);

    /**
     * @brief The view matrix of an eye at @p eye looking at @p target, with
     * @p up pointing up on screen.
     */
    R3_EXPORT ase::Matrix4f lookAt(
            ase::Vector3f const& eye,
            ase::Vector3f const& target,
            ase::Vector3f const& up);

    /**
     * @brief The view of @p camera on a target of @p size pixels.
     *
     * An empty @p size gets the projection of a square target.
     */
    R3_EXPORT View makeView(Camera const& camera, ase::Vector2i size);

    /**
     * @brief The pixel @p point lands on in @p view, x right and y down from
     * the top-left corner.
     *
     * Empty for a point at or behind the eye. A point outside the view
     * gives a pixel outside the target.
     */
    R3_EXPORT std::optional<ase::Vector2f> projectToPixel(
            View const& view,
            ase::Vector3f const& point);
} // namespace r3
