#include "scene.h"

#include "debugmarks.h"
#include "glue.h"

#include "crowd.h"

#include <r3/boxes.h>
#include <r3/ground.h>
#include <r3/marks.h>
#include <r3/shadow.h>

#include <bq/signal/arraysignal.h>
#include <bq/signal/constant.h>

#include <cmath>
#include <map>
#include <memory>

namespace animview
{
    namespace
    {
        float const targetHeight = 0.9f;
        ase::Vector3f const crowdTarget(0.0f, 0.0f, -4.5f);
        r3::Time const crowdLength(12000000);

        using GhostTracks =
            std::map<int, std::shared_ptr<r3::PoseTrack const>>;

        r3::Content nothing()
        {
            return bq::signal::constant(r3::ProviderList());
        }

        r3::Content ghostContent(
                GhostTracks const& tracks,
                int rollout,
                r3::SkeletonShape const& shape,
                r3::Source<r3::Time> const& clock,
                bq::signal::AnySignal<float> const& alpha)
        {
            auto const found = tracks.find(rollout);
            if (found == tracks.end())
            {
                return nothing();
            }
            auto const track = found->second;
            return r3::lift(
                    [shape, track, clock](float a)
                    {
                        return ghostSkeletons(shape, { track }, a, clock);
                    },
                    alpha);
        }
    } // anonymous namespace

    r3::Camera orbitCamera(Orbit const& orbit, ase::Vector3f const& target)
    {
        r3::Camera camera;
        camera.target = target;
        camera.position = camera.target + orbit.distance * ase::Vector3f(
                std::cos(orbit.pitch) * std::sin(orbit.yaw),
                std::sin(orbit.pitch),
                std::cos(orbit.pitch) * std::cos(orbit.yaw));
        camera.zNear = 0.1f;
        return camera;
    }

    r3::Camera followCamera(Orbit const& orbit, r3::Pose const& pose)
    {
        float const x = orbit.follow && !pose.bones.empty()
            ? pose.bones[Torso].origin.x()
            : 0.0f;
        return orbitCamera(orbit, ase::Vector3f(x, targetHeight, 0.0f));
    }

    Scene makeScene(
            Trajectory const& trajectory,
            r3::Source<r3::Playback> playback,
            r3::Source<Orbit> orbit,
            std::vector<Ghost> const& ghosts,
            bq::signal::AnySignal<std::vector<int>> shown,
            bq::signal::AnySignal<SceneOptions> options)
    {
        auto const track = toTrack(
                trajectory.model,
                trajectory.states,
                trajectory.dt,
                trajectory.terrain.floorHeight);
        r3::Time const begin = track->start;
        r3::Time const end = track->end();
        r3::Source<r3::Pose> const pose =
            r3::trajectory(r3::constant(track), playback);

        r3::SkeletonShape const shape = bipedShape(trajectory.model);
        auto const skeleton = r3::skeleton(shape, pose);
        r3::Ground ground;
        ground.cellSize = 0.25f;

        r3::Source<r3::Pose> const com = r3::trajectory(
                r3::constant(centerOfMassTrack(
                        trajectory.model,
                        trajectory.states,
                        trajectory.dt,
                        trajectory.terrain.floorHeight)),
                playback);
        std::vector<r3::Box> const terrain = terrainBoxes(trajectory.terrain);
        auto const marks = r3::marks(r3::map(
                    [shape, terrain](
                        r3::Time,
                        r3::Pose const& p,
                        r3::Pose const& c)
                    {
                        if (c.bones.empty())
                        {
                            return std::vector<r3::Mark>();
                        }
                        return debugMarks(
                                shape,
                                p,
                                c.bones[0].origin,
                                terrain);
                    },
                    pose,
                    com));

        auto tracks = std::make_shared<GhostTracks>();
        for (Ghost const& ghost : ghosts)
        {
            (*tracks)[ghost.rollout] = toTrack(
                    trajectory.model,
                    ghost.states,
                    ghost.dt,
                    trajectory.terrain.floorHeight);
        }
        r3::Source<r3::Time> const clock = r3::map(
                [begin, end](r3::Time frame, r3::Playback const& p)
                {
                    return r3::playbackTime(p, frame, begin, end);
                },
                playback);
        auto const alpha = options.map([](SceneOptions const& o)
                {
                    return o.ghostAlpha;
                });

        r3::Content content = r3::group({
                r3::content(r3::ground(r3::constant(ground))),
                r3::content(skeleton),
                r3::when(
                    options.map([](SceneOptions const& o)
                        {
                            return o.shadow;
                        }),
                    r3::content(r3::flatShadow(
                            { skeleton },
                            r3::constant(r3::FlatShadow())))),
                r3::when(
                    options.map([](SceneOptions const& o)
                        {
                            return o.marks;
                        }),
                    r3::content(marks)),
                trajectory.terrain.boxCount > 0
                    ? r3::content(r3::boxes(r3::constant(terrain)))
                    : nothing(),
                bq::signal::forEach(
                    std::move(shown),
                    [](int rollout)
                    {
                        return rollout;
                    },
                    [tracks, shape, clock, alpha](
                        bq::signal::AnySignal<int>,
                        int rollout)
                    {
                        return ghostContent(
                                *tracks,
                                rollout,
                                shape,
                                clock,
                                alpha);
                    }),
                });

        return Scene{
            track,
            begin,
            end,
            pose,
            r3::map(
                    [](r3::Time, Orbit const& o, r3::Pose const& p)
                    {
                        return followCamera(o, p);
                    },
                    orbit,
                    pose),
            std::move(content),
        };
    }

    Orbit crowdOrbit()
    {
        Orbit orbit;
        orbit.yaw = 0.3f;
        orbit.pitch = 0.5f;
        orbit.distance = 24.0f;
        orbit.follow = false;
        return orbit;
    }

    Scene makeCrowdScene(
            r3::Source<r3::Playback> playback,
            r3::Source<Orbit> orbit)
    {
        r3::Source<r3::Time> const clock = r3::map(
                [](r3::Time frame, r3::Playback const& p)
                {
                    return r3::playbackTime(p, frame, r3::Time(0), crowdLength);
                },
                playback);
        return Scene{
            nullptr,
            r3::Time(0),
            crowdLength,
            r3::constant(r3::Pose()),
            r3::map(
                    [](r3::Time, Orbit const& o)
                    {
                        return orbitCamera(o, crowdTarget);
                    },
                    orbit),
            bq::signal::constant(r3shot::makeCrowd(clock).providers),
        };
    }

    bq::signal::AnySignal<r3::Forward> forward(Scene const& scene)
    {
        return r3::forward(
                bq::signal::constant(scene.camera),
                scene.content,
                bq::signal::constant(r3::constant(r3::Environment())));
    }
} // namespace animview
