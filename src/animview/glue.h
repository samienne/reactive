#pragma once

#include <r3/boxes.h>
#include <r3/skeleton.h>
#include <r3/track.h>

#include <synthanim/model.h>
#include <synthanim/state.h>
#include <synthanim/terrain.h>

#include <memory>
#include <vector>

namespace animview
{
    /**
     * @brief Bone indices of the biped skeleton.
     *
     * The first nine match synthanim::BipedBody.
     */
    enum BipedBone
    {
        Torso = 0,
        ThighL,
        ShinL,
        FootL,
        ThighR,
        ShinR,
        FootR,
        ToeL,
        ToeR,
        Head,
        BoneCount,
    };

    /**
     * @brief How far each leg sits from the middle plane, in metres.
     */
    float const legOffset = 0.10f;

    /**
     * @brief The drawn shape of a synthanim::makeHumanBiped model.
     *
     * Left limbs are blue, right limbs orange.
     */
    r3::SkeletonShape bipedShape(synthanim::Model const& model);

    /**
     * @brief The planar state as a 3D pose: sim x forward, y up; the left
     * limbs sit at -z and the right ones at +z.
     *
     * Each rear foot spans heel to ball contact and each toe ball to toe
     * tip, with the sole on the contact line, so a grounded foot rests on
     * the floor. @p floor moves to y = 0.
     */
    r3::Pose toPose(
            synthanim::Model const& model,
            synthanim::State const& state,
            double floor = 0.0);

    /**
     * @brief Poses of @p states, which are @p dt apart, thinned to about
     * one per 4 ms.
     *
     * States after the last whole stride are dropped.
     */
    std::shared_ptr<r3::PoseTrack const> toTrack(
            synthanim::Model const& model,
            std::vector<synthanim::State> const& states,
            double dt,
            double floor = 0.0);

    /**
     * @brief The whole body's centre of mass along toTrack(), as a pose of
     * one bone whose origin is the centre, in the middle plane.
     */
    std::shared_ptr<r3::PoseTrack const> centerOfMassTrack(
            synthanim::Model const& model,
            std::vector<synthanim::State> const& states,
            double dt,
            double floor = 0.0);

    /**
     * @brief The terrain boxes as r3 boxes, 1 m deep, with the floor at
     * y = 0.
     */
    std::vector<r3::Box> terrainBoxes(synthanim::Terrain const& terrain);
} // namespace animview
