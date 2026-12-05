#pragma once

#include <r3/boxes.h>
#include <r3/marks.h>
#include <r3/skeleton.h>

#include <ase/vector.h>

#include <vector>

namespace animview
{
    /**
     * @brief How far above the floor a sole point still counts as touching
     * it, in metres.
     */
    float const contactTolerance = 0.02f;

    /**
     * @brief The height of the floor under @p p: the highest top of the
     * boxes of @p terrain whose footprint holds @p p and whose bottom is
     * not above it, or 0.
     *
     * The boxes must not be rotated.
     */
    float floorBelow(
            std::vector<r3::Box> const& terrain,
            ase::Vector3f const& p);

    /**
     * @brief The heel, ball and toe tip of both feet that are at most
     * @p tolerance above floorBelow(), left heel first.
     *
     * Heel and ball are the ends of the lower edge of each rear foot bone
     * in the middle of its depth, the toe tip the front end of that of
     * the toe bone.
     */
    std::vector<ase::Vector3f> footContacts(
            r3::SkeletonShape const& shape,
            r3::Pose const& pose,
            std::vector<r3::Box> const& terrain,
            float tolerance = contactTolerance);

    /**
     * @brief Marks for the centre of mass @p com, its plumb line to the
     * floor and the point below it, and the feet's contacts, each on the
     * floor, and a line from a foot's rearmost to its foremost contact
     * when it touches at two or more.
     *
     * The floor is floorBelow() of @p terrain.
     */
    std::vector<r3::Mark> debugMarks(
            r3::SkeletonShape const& shape,
            r3::Pose const& pose,
            ase::Vector3f const& com,
            std::vector<r3::Box> const& terrain);
} // namespace animview
