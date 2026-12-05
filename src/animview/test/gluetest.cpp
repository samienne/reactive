#include "glue.h"

#include <synthanim/dynamics.h>

#include <gtest/gtest.h>

#include <cmath>

namespace
{
    float const tolerance = 1e-4f;

    synthanim::Model const model = synthanim::makeHumanBiped(1.75, 75);

    ase::Vector3f at(
            r3::Pose const& pose,
            int bone,
            ase::Vector2f const& local)
    {
        r3::BonePose const& b = pose.bones[bone];
        return b.origin
            + b.rotation * ase::Vector3f(local.x(), local.y(), 0.0f);
    }

    ase::Vector3f direction(r3::Pose const& pose, int bone)
    {
        return pose.bones[bone].rotation * ase::Vector3f::UnitX();
    }

    ase::Vector2f xy(ase::Vector3f const& v)
    {
        return ase::Vector2f(v.x(), v.y());
    }

    ase::Vector2f toVector(synthanim::Vec2 v)
    {
        return ase::Vector2f(
                static_cast<float>(v.x),
                static_cast<float>(v.y));
    }

    // A stepping state away from rest: hips, knees, ankles and toes bent.
    synthanim::State bentState()
    {
        synthanim::State state =
            synthanim::restState(model, synthanim::flatTerrain());
        state.q[0] = 0.4;
        state.q[2] = 0.1;
        state.q[3] = 0.5;
        state.q[4] = -0.8;
        state.q[5] = 0.2;
        state.q[6] = -0.3;
        state.q[7] = -0.2;
        state.q[8] = -0.1;
        state.q[9] = 0.5;
        state.q[10] = -0.2;
        return state;
    }
} // anonymous namespace

TEST(AnimviewGlue, restPoseStandsOnTheFloor)
{
    r3::SkeletonShape const shape = animview::bipedShape(model);
    synthanim::State const rest =
        synthanim::restState(model, synthanim::flatTerrain());
    r3::Pose const pose = animview::toPose(model, rest);
    ASSERT_EQ(pose.bones.size(), shape.bones.size());

    EXPECT_NEAR(direction(pose, animview::ThighL).y(), -1.0f, 0.02f);
    EXPECT_NEAR(direction(pose, animview::FootR).x(), 1.0f, 0.02f);
    EXPECT_NEAR(direction(pose, animview::Torso).y(), 1.0f, 0.02f);
    EXPECT_LT(pose.bones[animview::ThighL].origin.z(), 0.0f);
    EXPECT_GT(pose.bones[animview::ThighR].origin.z(), 0.0f);
    EXPECT_EQ(pose.bones[animview::Torso].origin.z(), 0.0f);

    for (int foot : { animview::FootL, animview::FootR })
    {
        float const start = shape.bones[foot].startWidth;
        float const heel = at(pose, foot, { 0.0f, -start / 2 }).y();
        EXPECT_NEAR(heel, 0.0f, 0.01f);
    }
}

TEST(AnimviewGlue, bonesFollowSimulatorKinematics)
{
    r3::SkeletonShape const shape = animview::bipedShape(model);
    synthanim::State const state = bentState();
    synthanim::Kinematics const kin =
        synthanim::computeKinematics(model, state);
    r3::Pose const pose = animview::toPose(model, state);

    for (int body : { animview::Torso,
            animview::ThighL,
            animview::ShinL,
            animview::ThighR,
            animview::ShinR })
    {
        EXPECT_TRUE(xy(pose.bones[body].origin)
                .isApprox(toVector(kin.origin[body]), tolerance))
            << body;
        float const length = shape.bones[body].length;
        EXPECT_NEAR(length, model.bones[body].length, tolerance);
    }

    for (int side = 0; side < 2; ++side)
    {
        int const thigh = side == 0 ? animview::ThighL : animview::ThighR;
        int const foot = thigh + 2;
        ase::Vector2f const knee =
            xy(at(pose, thigh, { shape.bones[thigh].length, 0.0f }));
        EXPECT_TRUE(knee.isApprox(toVector(kin.origin[thigh + 1]), tolerance));
        ase::Vector2f const ankle = xy(at(
                    pose,
                    thigh + 1,
                    { shape.bones[thigh + 1].length, 0.0f }));
        EXPECT_TRUE(ankle.isApprox(toVector(kin.origin[foot]), tolerance));

        r3::BoneShape const& f = shape.bones[foot];
        ase::Vector2f const heel =
            xy(at(pose, foot, { 0.0f, -f.startWidth / 2 }));
        ase::Vector2f const ball =
            xy(at(pose, foot, { f.length, -f.endWidth / 2 }));
        int const toeBone = side == 0 ? animview::ToeL : animview::ToeR;
        r3::BoneShape const& t = shape.bones[toeBone];
        ase::Vector2f const tip =
            xy(at(pose, toeBone, { t.length, -t.endWidth / 2 }));
        auto const contact = [&](synthanim::FootContact point)
        {
            int const i = synthanim::footContact(side, point);
            return toVector(synthanim::pointPosition(kin, model.contacts[i]));
        };
        EXPECT_LT((heel - contact(synthanim::kHeelContact)).norm(), 1e-4f);
        EXPECT_LT((ball - contact(synthanim::kBallContact)).norm(), 1e-3f);
        EXPECT_LT((tip - contact(synthanim::kToeTipContact)).norm(), 1e-3f);
    }

    ase::Vector2f const head = xy(at(
                pose,
                animview::Head,
                { shape.bones[animview::Head].length / 2, 0.0f }));
    EXPECT_TRUE(head.isApprox(
                toVector(synthanim::pointPosition(kin, model.head)),
                tolerance));
}

TEST(AnimviewGlue, floorMovesToZero)
{
    synthanim::State const state = bentState();
    r3::Pose const low = animview::toPose(model, state);
    r3::Pose const high = animview::toPose(model, state, 0.25);
    for (size_t i = 0; i < low.bones.size(); ++i)
    {
        EXPECT_NEAR(
                low.bones[i].origin.y() - high.bones[i].origin.y(),
                0.25f,
                tolerance);
    }
}

TEST(AnimviewGlue, trackThinsToAboutFourMilliseconds)
{
    std::vector<synthanim::State> states(10, bentState());
    for (size_t i = 0; i < states.size(); ++i)
    {
        states[i].time = 0.5 + 0.001 * i;
        states[i].q[0] = 0.1 * i;
    }

    auto const track = animview::toTrack(model, states, 0.001);
    EXPECT_EQ(track->start, r3::Time(500000));
    EXPECT_EQ(track->step, r3::Time(4000));
    ASSERT_EQ(track->poses.size(), 3u);
    EXPECT_NEAR(
            track->poses[2].bones[animview::Torso].origin.x(),
            0.8f,
            tolerance);

    auto const coarse = animview::toTrack(model, states, 0.01);
    EXPECT_EQ(coarse->step, r3::Time(10000));
    EXPECT_EQ(coarse->poses.size(), 10u);

    EXPECT_TRUE(animview::toTrack(model, {}, 0.001)->poses.empty());
}

TEST(AnimviewGlue, terrainBoxesSitOnTheFloor)
{
    synthanim::Terrain terrain = synthanim::flatTerrain(0.5);
    terrain.boxCount = 1;
    terrain.boxes[0] = { { 1.0, 0.5 }, { 2.0, 0.7 } };
    auto const boxes = animview::terrainBoxes(terrain);
    ASSERT_EQ(boxes.size(), 1u);
    EXPECT_TRUE(boxes[0].center.isApprox(ase::Vector3f(1.5f, 0.1f, 0.0f)));
    EXPECT_TRUE(boxes[0].size.isApprox(ase::Vector3f(1.0f, 0.2f, 1.0f)));
}
