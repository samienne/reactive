#include "crowd.h"

#include <r3/batch.h>
#include <r3/boxes.h>
#include <r3/ground.h>
#include <r3/material.h>
#include <r3/mesh.h>

#include <Eigen/Geometry>

#include <algorithm>
#include <cmath>
#include <optional>

namespace r3shot
{
    namespace
    {
        float const pi = 3.14159265f;
        float const footLength = 0.22f;
        float const legOffset = 0.12f;
        float const walkSpeed = 1.3f;
        float const walkPeriod = 1.0f;

        r3::BoneShape boneShape(
                float length,
                float startWidth,
                float endWidth,
                float depth,
                ase::Vector3f color)
        {
            r3::BoneShape bone;
            bone.length = length;
            bone.startWidth = startWidth;
            bone.endWidth = endWidth;
            bone.depth = depth;
            bone.color << color, 1.0f;
            return bone;
        }

        struct Leg
        {
            float thigh = 0.0f;
            float shank = 0.0f;
            float foot = 0.0f;
        };

        ase::Vector3f direction(float angle)
        {
            return ase::Vector3f(std::cos(angle), std::sin(angle), 0.0f);
        }

        r3::BonePose bonePose(ase::Vector3f const& origin, float angle)
        {
            r3::BonePose bone;
            bone.origin = origin;
            bone.rotation = Eigen::AngleAxisf(angle, ase::Vector3f::UnitZ());
            return bone;
        }

        // Bone angles about z; the knee bends while the leg swings forward.
        Leg legAt(float phase)
        {
            Leg leg;
            leg.thigh = -pi / 2.0f + 0.45f * std::sin(phase);
            float const knee = 0.15f + 0.7f * std::max(0.0f, std::cos(phase));
            leg.shank = leg.thigh - knee;
            leg.foot = 0.3f * (leg.shank + pi / 2.0f);
            return leg;
        }

        // The lowest point of the leg below the hip.
        float legDrop(Leg const& leg)
        {
            ase::Vector3f const ankle = thighLength * direction(leg.thigh)
                + shankLength * direction(leg.shank);
            ase::Vector3f const toe = ankle + footLength * direction(leg.foot);
            return -std::min(ankle.y(), toe.y()) + 0.033f;
        }

        void placeLeg(
                r3::Pose& pose,
                int first,
                ase::Vector3f const& hip,
                Leg const& leg)
        {
            ase::Vector3f const knee = hip + thighLength * direction(leg.thigh);
            ase::Vector3f const ankle =
                knee + shankLength * direction(leg.shank);
            pose.bones[first] = bonePose(hip, leg.thigh);
            pose.bones[first + 1] = bonePose(knee, leg.shank);
            pose.bones[first + 2] = bonePose(ankle, leg.foot);
        }

        r3::Pose walkPose(float seconds)
        {
            float const phase = 2.0f * pi * seconds / walkPeriod;
            Leg const left = legAt(phase);
            Leg const right = legAt(phase + pi);
            float const height = std::max(legDrop(left), legDrop(right));
            ase::Vector3f const pelvis(walkSpeed * seconds, height, 0.0f);
            float const lean = pi / 2.0f - 0.08f;

            r3::Pose pose;
            pose.bones.resize(BoneCount);
            pose.bones[Torso] = bonePose(pelvis, lean);
            pose.bones[Head] = bonePose(
                    pelvis + torsoLength * direction(lean),
                    lean);
            placeLeg(
                    pose,
                    LeftThigh,
                    pelvis - ase::Vector3f(0.0f, 0.0f, legOffset),
                    left);
            placeLeg(
                    pose,
                    RightThigh,
                    pelvis + ase::Vector3f(0.0f, 0.0f, legOffset),
                    right);
            return pose;
        }

        struct Walker
        {
            size_t bone = 0;
            r3::Time lag{ 0 };
            ase::Vector3f offset = ase::Vector3f::Zero();
        };

        int const fieldSide = 20;
        float const fieldSpacing = 0.9f;
        int const walkerCount = 8;

        // The walk repeated past the one cycle of @p track, a stride on per
        // cycle.
        r3::BonePose walkBone(
                r3::PoseTrack const& track,
                size_t bone,
                r3::Time time)
        {
            r3::Time const period = track.end() - track.start;
            double const cycle = std::floor(
                    static_cast<double>(time.count()) / period.count());
            r3::BonePose pose = r3::sampleBone(
                    track,
                    bone,
                    time - period * static_cast<int64_t>(cycle));
            pose.origin.x() +=
                static_cast<float>(cycle) * walkSpeed * walkPeriod;
            return pose;
        }
    } // anonymous namespace

    r3::Box box(
            ase::Vector3f center,
            ase::Vector3f size,
            ase::Vector3f color,
            float yaw)
    {
        r3::Box b;
        b.center = center;
        b.size = size;
        b.color = color;
        b.rotation = Eigen::AngleAxisf(yaw, ase::Vector3f::UnitY());
        return b;
    }

    r3::SkeletonShape bipedShape()
    {
        ase::Vector3f const body(0.7f, 0.7f, 0.72f);
        ase::Vector3f const left(0.2f, 0.4f, 0.9f);
        ase::Vector3f const right(0.95f, 0.5f, 0.15f);

        r3::SkeletonShape shape;
        shape.bones.resize(BoneCount);
        shape.bones[Torso] = boneShape(torsoLength, 0.24f, 0.29f, 0.34f, body);
        shape.bones[Head] = boneShape(0.22f, 0.17f, 0.17f, 0.15f, body);
        auto const limb = [&shape](int first, ase::Vector3f const& color)
        {
            shape.bones[first] =
                boneShape(thighLength, 0.15f, 0.11f, 0.14f, color);
            shape.bones[first + 1] =
                boneShape(shankLength, 0.1f, 0.075f, 0.1f, color);
            shape.bones[first + 2] =
                boneShape(footLength, 0.066f, 0.044f, 0.075f, color);
        };
        limb(LeftThigh, left);
        limb(RightThigh, right);
        return shape;
    }

    std::shared_ptr<r3::PoseTrack const> walkTrack()
    {
        int const samples = 100;
        auto track = std::make_shared<r3::PoseTrack>();
        track->step = r3::Time(10000);
        for (int i = 0; i <= samples; ++i)
        {
            track->poses.push_back(walkPose(walkPeriod * i / samples));
        }
        return track;
    }

    std::vector<r3::Box> fieldBoxes()
    {
        std::vector<ase::Vector3f> const colors = {
            ase::Vector3f(0.8f, 0.12f, 0.08f),
            ase::Vector3f(0.15f, 0.65f, 0.15f),
            ase::Vector3f(0.1f, 0.25f, 0.85f),
        };

        std::vector<r3::Box> boxes;
        for (int z = 0; z < fieldSide; ++z)
        {
            for (int x = 0; x < fieldSide; ++x)
            {
                size_t const i = boxes.size();
                boxes.push_back(box(
                            ase::Vector3f(
                                (x - fieldSide / 2) * fieldSpacing,
                                0.2f,
                                -2.0f - z * fieldSpacing),
                            ase::Vector3f(0.5f, 0.4f, 0.5f),
                            colors[i % colors.size()]));
            }
        }
        return boxes;
    }

    Crowd makeCrowd(r3::Source<r3::Time> clock)
    {
        auto const track = walkTrack();
        r3::SkeletonShape const shape = bipedShape();

        auto rows = std::make_shared<std::vector<Walker>>();
        std::vector<Walker> starts;
        for (int w = 0; w < walkerCount; ++w)
        {
            Walker walker;
            walker.lag = r3::Time(w * 37000);
            walker.offset = ase::Vector3f(-3.0f, 0.0f, 5.0f - 0.9f * w);
            starts.push_back(walker);
            for (size_t bone = 0; bone < BoneCount; ++bone)
            {
                walker.bone = bone;
                rows->push_back(walker);
            }
        }

        Crowd crowd;
        crowd.camera.position = ase::Vector3f(4.0f, 9.0f, 12.0f);
        crowd.camera.target = ase::Vector3f(-1.0f, 0.0f, -4.0f);
        crowd.boxes = fieldBoxes();
        crowd.providers = {
            r3::ground(r3::constant(r3::Ground())),
            r3::boxes(r3::constant(crowd.boxes)),
            r3::batch(
                    r3::constant(std::shared_ptr<std::vector<Walker> const>(
                            std::move(rows))),
                    [track, shape](Walker const& walker, r3::Time t)
                    {
                        r3::BonePose bone = walkBone(
                                *track,
                                walker.bone,
                                t + walker.lag);
                        bone.origin += walker.offset;
                        return std::optional<r3::ObjectData>(r3::boneObject(
                                    shape.bones[walker.bone],
                                    bone));
                    },
                    r3::boneMesh(),
                    r3::boneMaterial(),
                    std::move(clock)),
        };
        crowd.walkers = [track, starts](r3::Time t)
        {
            std::vector<r3::Pose> walkers;
            for (Walker const& walker : starts)
            {
                r3::Pose pose;
                for (size_t bone = 0; bone < BoneCount; ++bone)
                {
                    pose.bones.push_back(
                            walkBone(*track, bone, t + walker.lag));
                    pose.bones.back().origin += walker.offset;
                }
                walkers.push_back(std::move(pose));
            }
            return walkers;
        };
        return crowd;
    }
} // namespace r3shot
