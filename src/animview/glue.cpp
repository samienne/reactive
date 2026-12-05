#include "glue.h"

#include <synthanim/dynamics.h>

#include <Eigen/Geometry>

#include <algorithm>
#include <cmath>
#include <functional>

namespace animview
{
    namespace
    {
        ase::Vector3f const bodyColor(0.7f, 0.7f, 0.72f);
        ase::Vector3f const leftColor(0.2f, 0.4f, 0.9f);
        ase::Vector3f const rightColor(0.95f, 0.5f, 0.15f);

        // The head is centred on the model's head point.
        double const headToTorso = 0.48;

        r3::BoneShape boneShape(
                double length,
                double start,
                double end,
                double depth,
                ase::Vector3f const& color)
        {
            r3::BoneShape bone;
            bone.length = static_cast<float>(length);
            bone.startWidth = static_cast<float>(start * length);
            bone.endWidth = static_cast<float>(end * length);
            bone.depth = static_cast<float>(depth * length);
            bone.color << color, 1.0f;
            return bone;
        }

        synthanim::Vec2 rotate(double angle, synthanim::Vec2 v)
        {
            double const c = std::cos(angle);
            double const s = std::sin(angle);
            return { c * v.x - s * v.y, s * v.x + c * v.y };
        }

        r3::BonePose bonePose(
                synthanim::Vec2 origin,
                double angle,
                float z,
                double floor)
        {
            r3::BonePose bone;
            bone.origin = ase::Vector3f(
                    static_cast<float>(origin.x),
                    static_cast<float>(origin.y - floor),
                    z);
            bone.rotation = Eigen::AngleAxisf(
                    static_cast<float>(angle),
                    ase::Vector3f::UnitZ());
            return bone;
        }

        double direction(
                synthanim::Model const& model,
                synthanim::Kinematics const& kin,
                int body)
        {
            synthanim::Vec2 const d =
                rotate(kin.angle[body], model.bones[body].axis);
            return std::atan2(d.y, d.x);
        }

        // A foot bone is tilted down by the angle of its taper so that its
        // lower edge, not its axis, runs between its two contacts.
        r3::BonePose footPose(
                synthanim::Model const& model,
                synthanim::Kinematics const& kin,
                r3::BoneShape const& shape,
                int from,
                int to,
                float z,
                double floor)
        {
            synthanim::Vec2 const h =
                synthanim::pointPosition(kin, model.contacts[from]);
            synthanim::Vec2 const t =
                synthanim::pointPosition(kin, model.contacts[to]);
            double const sole = std::atan2(t.y - h.y, t.x - h.x);
            double const taper = std::atan2(
                    0.5 * (shape.startWidth - shape.endWidth),
                    shape.length);
            double const angle = sole - taper;
            synthanim::Vec2 const up = rotate(angle, { 0.0, 1.0 });
            return bonePose(
                    h + (0.5 * shape.startWidth) * up,
                    angle,
                    z,
                    floor);
        }
    } // anonymous namespace

    r3::SkeletonShape bipedShape(synthanim::Model const& model)
    {
        auto const& bones = model.bones;
        synthanim::Vec2 const heel =
            model.contacts[synthanim::kHeelContact].local;
        synthanim::Vec2 const ball =
            model.contacts[synthanim::kBallContact].local;
        synthanim::Vec2 const tip =
            model.contacts[synthanim::kToeTipContact].local;
        double const rearLength = std::hypot(ball.x - heel.x, ball.y - heel.y);
        double const toeLength = std::hypot(tip.x, tip.y);
        double const footLength = rearLength + toeLength;
        double const ballWidth = 0.30 - 0.10 * rearLength / footLength;

        r3::SkeletonShape shape;
        shape.bones.resize(BoneCount);
        shape.bones[Torso] = boneShape(
                bones[synthanim::kTorso].length,
                0.45,
                0.55,
                0.65,
                bodyColor);
        shape.bones[Head] = boneShape(
                headToTorso * bones[synthanim::kTorso].length,
                0.75,
                0.75,
                0.75,
                bodyColor);
        for (int side = 0; side < 2; ++side)
        {
            int const thigh = side == 0 ? ThighL : ThighR;
            ase::Vector3f const& color = side == 0 ? leftColor : rightColor;
            shape.bones[thigh] = boneShape(
                    bones[thigh].length,
                    0.33,
                    0.24,
                    0.30,
                    color);
            shape.bones[thigh + 1] = boneShape(
                    bones[thigh + 1].length,
                    0.24,
                    0.17,
                    0.23,
                    color);
            shape.bones[thigh + 2] = boneShape(
                    rearLength,
                    0.30 * footLength / rearLength,
                    ballWidth * footLength / rearLength,
                    0.34 * footLength / rearLength,
                    color);
            shape.bones[side == 0 ? ToeL : ToeR] = boneShape(
                    toeLength,
                    ballWidth * footLength / toeLength,
                    0.20 * footLength / toeLength,
                    0.34 * footLength / toeLength,
                    color);
        }
        return shape;
    }

    namespace
    {
        r3::Pose posed(
                synthanim::Model const& model,
                r3::SkeletonShape const& shape,
                synthanim::State const& state,
                double floor)
        {
            synthanim::Kinematics const kin =
                synthanim::computeKinematics(model, state);

            r3::Pose pose;
            pose.bones.resize(BoneCount);
            pose.bones[Torso] = bonePose(
                    kin.origin[synthanim::kTorso],
                    direction(model, kin, synthanim::kTorso),
                    0.0f,
                    floor);

            synthanim::Vec2 const neck =
                synthanim::pointPosition(kin, model.head)
                - rotate(
                        kin.angle[synthanim::kTorso],
                        (0.5 * shape.bones[Head].length)
                            * model.bones[synthanim::kTorso].axis);
            pose.bones[Head] = bonePose(
                    neck,
                    direction(model, kin, synthanim::kTorso),
                    0.0f,
                    floor);

            for (int side = 0; side < 2; ++side)
            {
                int const thigh = side == 0 ? ThighL : ThighR;
                float const z = side == 0 ? -legOffset : legOffset;
                for (int body = thigh; body < thigh + 2; ++body)
                {
                    pose.bones[body] = bonePose(
                            kin.origin[body],
                            direction(model, kin, body),
                            z,
                            floor);
                }
                pose.bones[thigh + 2] = footPose(
                        model,
                        kin,
                        shape.bones[thigh + 2],
                        synthanim::footContact(side, synthanim::kHeelContact),
                        synthanim::footContact(side, synthanim::kBallContact),
                        z,
                        floor);
                int const toe = side == 0 ? ToeL : ToeR;
                pose.bones[toe] = footPose(
                        model,
                        kin,
                        shape.bones[toe],
                        synthanim::footContact(side, synthanim::kBallContact),
                        synthanim::footContact(
                            side,
                            synthanim::kToeTipContact),
                        z,
                        floor);
            }
            return pose;
        }
    } // anonymous namespace

    r3::Pose toPose(
            synthanim::Model const& model,
            synthanim::State const& state,
            double floor)
    {
        return posed(model, bipedShape(model), state, floor);
    }

    namespace
    {
        std::shared_ptr<r3::PoseTrack const> sampled(
                std::vector<synthanim::State> const& states,
                double dt,
                std::function<r3::Pose(synthanim::State const&)> const& pose)
        {
            auto track = std::make_shared<r3::PoseTrack>();
            if (states.empty() || dt <= 0.0)
            {
                return track;
            }

            auto const stride = static_cast<size_t>(
                    std::max(1.0, std::round(0.004 / dt)));
            track->start = r3::Time(std::llround(states.front().time * 1e6));
            track->step = r3::Time(std::llround(dt * stride * 1e6));
            for (size_t i = 0; i < states.size(); i += stride)
            {
                track->poses.push_back(pose(states[i]));
            }
            return track;
        }
    } // anonymous namespace

    std::shared_ptr<r3::PoseTrack const> toTrack(
            synthanim::Model const& model,
            std::vector<synthanim::State> const& states,
            double dt,
            double floor)
    {
        r3::SkeletonShape const shape = bipedShape(model);
        return sampled(
                states,
                dt,
                [&](synthanim::State const& state)
                {
                    return posed(model, shape, state, floor);
                });
    }

    std::shared_ptr<r3::PoseTrack const> centerOfMassTrack(
            synthanim::Model const& model,
            std::vector<synthanim::State> const& states,
            double dt,
            double floor)
    {
        return sampled(
                states,
                dt,
                [&](synthanim::State const& state)
                {
                    synthanim::Vec2 const com = synthanim::centerOfMass(
                            model,
                            synthanim::computeKinematics(model, state));
                    r3::Pose pose;
                    pose.bones.push_back(bonePose(com, 0.0, 0.0f, floor));
                    return pose;
                });
    }

    std::vector<r3::Box> terrainBoxes(synthanim::Terrain const& terrain)
    {
        std::vector<r3::Box> boxes;
        for (int i = 0; i < terrain.boxCount; ++i)
        {
            synthanim::Box const& b = terrain.boxes[i];
            r3::Box box;
            box.center = ase::Vector3f(
                    static_cast<float>(0.5 * (b.min.x + b.max.x)),
                    static_cast<float>(
                        0.5 * (b.min.y + b.max.y) - terrain.floorHeight),
                    0.0f);
            box.size = ase::Vector3f(
                    static_cast<float>(b.max.x - b.min.x),
                    static_cast<float>(b.max.y - b.min.y),
                    1.0f);
            box.color = ase::Vector3f(0.55f, 0.5f, 0.42f);
            boxes.push_back(box);
        }
        return boxes;
    }
} // namespace animview
