#pragma once

#include "ghosts.h"
#include "trajfile.h"

#include <r3/content.h>
#include <r3/pass.h>
#include <r3/playback.h>
#include <r3/provider.h>
#include <r3/skeleton.h>
#include <r3/source.h>
#include <r3/track.h>
#include <r3/view.h>

#include <bq/signal/signal.h>

#include <memory>
#include <vector>

namespace animview
{
    /**
     * @brief A camera orbiting a target that follows the skeleton along x.
     */
    struct Orbit
    {
        float yaw = 0.3f;
        float pitch = 0.08f;
        float distance = 3.5f;
        bool follow = true;
    };

    /**
     * @brief A camera at @p orbit around @p target.
     */
    r3::Camera orbitCamera(Orbit const& orbit, ase::Vector3f const& target);

    /**
     * @brief orbitCamera() around a point 0.9 m up, above the torso of
     * @p pose when following, else above the origin.
     */
    r3::Camera followCamera(Orbit const& orbit, r3::Pose const& pose);

    /**
     * @brief What a trajectory shows: the ground, its terrain boxes, the
     * skeleton played back by a playback, and a camera following it.
     */
    struct Scene
    {
        std::shared_ptr<r3::PoseTrack const> track;
        r3::Time begin{ 0 };
        r3::Time end{ 0 };
        r3::Source<r3::Pose> pose;
        r3::Source<r3::Camera> camera;
        r3::Content content;
    };

    /**
     * @brief What makeScene() adds to the skeleton.
     *
     * @c marks shows debugMarks(); @c shadow flattens the skeleton, not
     * its ghosts, onto the floor along the default light; ghosts are drawn
     * at opacity @c ghostAlpha.
     */
    struct SceneOptions
    {
        bool marks = true;
        bool shadow = true;
        float ghostAlpha = 0.15f;
    };

    /**
     * @brief The Scene of @p trajectory, with the @p ghosts whose rollout
     * @p shown lists drawn faintly at the same track time as the skeleton.
     *
     * Each ghost is its own provider, kept while its rollout stays in
     * @p shown; a rollout that no ghost has shows nothing.
     */
    Scene makeScene(
            Trajectory const& trajectory,
            r3::Source<r3::Playback> playback,
            r3::Source<Orbit> orbit,
            std::vector<Ghost> const& ghosts,
            bq::signal::AnySignal<std::vector<int>> shown,
            bq::signal::AnySignal<SceneOptions> options);

    /**
     * @brief An orbit framing the whole of makeCrowdScene().
     */
    Orbit crowdOrbit();

    /**
     * @brief The r3shot crowd: a box field and a row of walkers, played
     * back by @p playback over a loop of a few seconds. It has no track.
     */
    Scene makeCrowdScene(
            r3::Source<r3::Playback> playback,
            r3::Source<Orbit> orbit);

    /**
     * @brief The forward setup of @p scene under a default environment.
     */
    bq::signal::AnySignal<r3::Forward> forward(Scene const& scene);
} // namespace animview
