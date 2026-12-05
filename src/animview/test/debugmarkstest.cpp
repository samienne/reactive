#include "debugmarks.h"
#include "glue.h"

#include <synthanim/dynamics.h>

#include <gtest/gtest.h>

#include <algorithm>

namespace
{
    synthanim::Model const model = synthanim::makeHumanBiped(1.75, 75);

    r3::Pose restPose()
    {
        return animview::toPose(
                model,
                synthanim::restState(model, synthanim::flatTerrain()));
    }

    r3::Pose lifted(r3::Pose pose, float height)
    {
        for (r3::BonePose& bone : pose.bones)
        {
            bone.origin.y() += height;
        }
        return pose;
    }

    size_t countKind(std::vector<r3::Mark> const& marks, r3::Mark::Kind kind)
    {
        return static_cast<size_t>(std::count_if(
                    marks.begin(),
                    marks.end(),
                    [kind](r3::Mark const& m)
                    {
                        return m.kind == kind;
                    }));
    }
} // anonymous namespace

TEST(AnimviewDebugMarks, restingFeetTouchAtHeelBallAndToe)
{
    r3::SkeletonShape const shape = animview::bipedShape(model);
    std::vector<ase::Vector3f> const contacts =
        animview::footContacts(shape, restPose(), {});
    ASSERT_EQ(contacts.size(), 6u);
    EXPECT_LT(contacts[0].z(), 0.0f);
    EXPECT_LT(contacts[0].x(), contacts[1].x());
    EXPECT_LT(contacts[1].x(), contacts[2].x());
    EXPECT_GT(contacts[3].z(), 0.0f);
    for (ase::Vector3f const& p : contacts)
    {
        EXPECT_NEAR(p.y(), 0.0f, 0.01f);
    }
}

TEST(AnimviewDebugMarks, contactNeedsTheSoleWithinTolerance)
{
    r3::SkeletonShape const shape = animview::bipedShape(model);
    r3::Pose const pose = restPose();
    EXPECT_EQ(
            animview::footContacts(shape, lifted(pose, 0.015f), {}).size(),
            6u);
    EXPECT_TRUE(animview::footContacts(shape, lifted(pose, 0.03f), {}).empty());
    EXPECT_TRUE(animview::footContacts(shape, lifted(pose, 0.015f), {}, 0.01f)
            .empty());
    EXPECT_EQ(
            animview::footContacts(shape, lifted(pose, -0.1f), {}).size(),
            6u);

    r3::Pose oneFoot = pose;
    oneFoot.bones[animview::FootR].origin.y() += 0.2f;
    oneFoot.bones[animview::ToeR].origin.y() += 0.2f;
    std::vector<ase::Vector3f> const left =
        animview::footContacts(shape, oneFoot, {});
    ASSERT_EQ(left.size(), 3u);
    EXPECT_LT(left[2].z(), 0.0f);

    r3::Pose heelOff = pose;
    heelOff.bones[animview::FootR].origin.y() += 0.2f;
    EXPECT_EQ(animview::footContacts(shape, heelOff, {}).size(), 4u);

    EXPECT_TRUE(animview::footContacts(shape, r3::Pose(), {}).empty());
}

TEST(AnimviewDebugMarks, marksCentreOfMassAndContactsOnTheFloor)
{
    r3::SkeletonShape const shape = animview::bipedShape(model);
    ase::Vector3f const com(0.1f, 0.95f, 0.0f);

    std::vector<r3::Mark> const resting =
        animview::debugMarks(shape, restPose(), com, {});
    ASSERT_EQ(resting.size(), 3u + 2u * 4u);
    EXPECT_EQ(resting[0].a, com);
    EXPECT_EQ(resting[1].b, ase::Vector3f(0.1f, 0.0f, 0.0f));
    EXPECT_EQ(resting[2].a, ase::Vector3f(0.1f, 0.0f, 0.0f));
    EXPECT_EQ(countKind(resting, r3::Mark::Kind::Line), 3u);
    for (size_t i = 3; i < resting.size(); ++i)
    {
        EXPECT_EQ(resting[i].a.y(), 0.0f);
    }

    std::vector<r3::Mark> const flying =
        animview::debugMarks(shape, lifted(restPose(), 0.5f), com, {});
    EXPECT_EQ(flying.size(), 3u);
}

TEST(AnimviewDebugMarks, floorIsTheTopOfABoxUnderThePoint)
{
    r3::Box box;
    box.center = ase::Vector3f(1.0f, 0.1f, 0.0f);
    box.size = ase::Vector3f(1.0f, 0.2f, 1.0f);
    std::vector<r3::Box> const terrain = { box };

    EXPECT_FLOAT_EQ(
            animview::floorBelow(terrain, ase::Vector3f(1.2f, 0.5f, 0.1f)),
            0.2f);
    EXPECT_FLOAT_EQ(
            animview::floorBelow(terrain, ase::Vector3f(2.0f, 0.5f, 0.0f)),
            0.0f);
    EXPECT_FLOAT_EQ(
            animview::floorBelow(terrain, ase::Vector3f(1.2f, -0.1f, 0.0f)),
            0.0f);

    r3::SkeletonShape const shape = animview::bipedShape(model);
    r3::Box under;
    under.size = ase::Vector3f(4.0f, 0.3f, 4.0f);
    under.center = ase::Vector3f(0.0f, 0.15f, 0.0f);
    r3::Pose const onBox = lifted(restPose(), 0.3f);
    EXPECT_TRUE(animview::footContacts(shape, onBox, {}).empty());
    EXPECT_EQ(animview::footContacts(shape, onBox, { under }).size(), 6u);

    ase::Vector3f const com(0.1f, 1.25f, 0.0f);
    std::vector<r3::Mark> const marks =
        animview::debugMarks(shape, onBox, com, { under });
    ASSERT_EQ(marks.size(), 3u + 2u * 4u);
    EXPECT_FLOAT_EQ(marks[1].b.y(), 0.3f);
    EXPECT_FLOAT_EQ(marks[3].a.y(), 0.3f);
}

TEST(AnimviewDebugMarks, centreOfMassTrackFollowsTheModel)
{
    synthanim::State state =
        synthanim::restState(model, synthanim::flatTerrain());
    state.time = 0.25;
    double const floor = 0.05;
    auto const track =
        animview::centerOfMassTrack(model, { state, state }, 0.004, floor);
    ASSERT_EQ(track->poses.size(), 2u);
    EXPECT_EQ(track->start, r3::Time(250000));

    synthanim::Vec2 const com = synthanim::centerOfMass(
            model,
            synthanim::computeKinematics(model, state));
    r3::BonePose const& bone = track->poses[0].bones.at(0);
    EXPECT_NEAR(bone.origin.x(), com.x, 1e-5);
    EXPECT_NEAR(bone.origin.y(), com.y - floor, 1e-5);
    EXPECT_EQ(bone.origin.z(), 0.0f);
}
