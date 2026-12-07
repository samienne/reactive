#pragma once

#include <r3/boxes.h>
#include <r3/provider.h>
#include <r3/skeleton.h>
#include <r3/source.h>
#include <r3/track.h>
#include <r3/view.h>

#include <functional>
#include <memory>
#include <vector>

namespace r3shot
{
    enum Bone
    {
        Torso,
        LeftThigh,
        LeftShank,
        LeftFoot,
        RightThigh,
        RightShank,
        RightFoot,
        Head,
        BoneCount,
    };

    float const thighLength = 0.45f;
    float const shankLength = 0.43f;
    float const torsoLength = 0.52f;

    r3::Box box(
            ase::Vector3f center,
            ase::Vector3f size,
            ase::Vector3f color,
            float yaw = 0.0f);

    /**
     * @brief A planar biped walking along +x with its left side at -z.
     */
    r3::SkeletonShape bipedShape();

    /**
     * @brief One walk cycle of bipedShape(), one second long.
     */
    std::shared_ptr<r3::PoseTrack const> walkTrack();

    std::vector<r3::Box> fieldBoxes();

    /**
     * @brief Four hundred boxes and a row of walkers from one batch.
     *
     * The walkers keep walking past the one cycle of walkTrack().
     */
    struct Crowd
    {
        r3::Camera camera;
        std::vector<r3::Box> boxes;
        r3::ProviderList providers;
        std::function<std::vector<r3::Pose>(r3::Time)> walkers;
    };

    Crowd makeCrowd(r3::Source<r3::Time> clock);
} // namespace r3shot
