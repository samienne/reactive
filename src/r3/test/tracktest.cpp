#include <r3/track.h>

#include <gtest/gtest.h>

#include <cmath>
#include <memory>

using namespace r3;

namespace
{
    float const pi = 3.14159265f;

    Eigen::Quaternionf aboutZ(float angle)
    {
        return Eigen::Quaternionf(
                Eigen::AngleAxisf(angle, ase::Vector3f::UnitZ()));
    }

    Pose onePose(ase::Vector3f origin, float angle)
    {
        Pose pose;
        pose.bones.push_back({ origin, aboutZ(angle) });
        return pose;
    }

    PoseTrack makeTrack()
    {
        PoseTrack track;
        track.start = Time(1000000);
        track.step = Time(100000);
        track.poses = {
            onePose(ase::Vector3f(0, 0, 0), 0.0f),
            onePose(ase::Vector3f(2, 0, 0), 1.0f),
            onePose(ase::Vector3f(2, 4, 0), 0.5f),
        };
        return track;
    }

    float angleOf(Eigen::Quaternionf const& q)
    {
        ase::Vector3f const x = q * ase::Vector3f::UnitX();
        return std::atan2(x.y(), x.x());
    }
} // anonymous namespace

TEST(R3Track, endIsTimeOfLastPose)
{
    PoseTrack track = makeTrack();
    EXPECT_EQ(Time(1200000), track.end());

    track.poses.clear();
    EXPECT_EQ(track.start, track.end());
}

TEST(R3Track, interpolateLerpsOriginAndSlerpsRotation)
{
    Pose const pose = interpolate(
            onePose(ase::Vector3f(0, 0, 0), 0.0f),
            onePose(ase::Vector3f(4, 2, 0), 1.0f),
            0.25f);

    ASSERT_EQ(1u, pose.bones.size());
    EXPECT_TRUE(pose.bones[0].origin.isApprox(ase::Vector3f(1, 0.5f, 0)));
    EXPECT_NEAR(0.25f, angleOf(pose.bones[0].rotation), 1e-5f);
}

TEST(R3Track, interpolateTakesShortestArc)
{
    Pose const pose = interpolate(
            onePose(ase::Vector3f::Zero(), 0.9f * pi),
            onePose(ase::Vector3f::Zero(), -0.9f * pi),
            0.5f);

    EXPECT_NEAR(pi, std::abs(angleOf(pose.bones[0].rotation)), 1e-4f);
}

TEST(R3Track, interpolateTakesMissingBonesAsIdentity)
{
    Pose two = onePose(ase::Vector3f(2, 0, 0), 0.0f);
    two.bones.push_back({ ase::Vector3f(0, 2, 0), aboutZ(1.0f) });

    Pose const pose = interpolate(Pose(), two, 0.5f);

    ASSERT_EQ(2u, pose.bones.size());
    EXPECT_TRUE(pose.bones[1].origin.isApprox(ase::Vector3f(0, 1, 0)));
    EXPECT_NEAR(0.5f, angleOf(pose.bones[1].rotation), 1e-5f);
}

TEST(R3Track, samplePoseAtSampleIsSample)
{
    PoseTrack const track = makeTrack();
    Pose const pose = samplePose(track, Time(1100000));

    EXPECT_TRUE(pose.bones[0].origin.isApprox(ase::Vector3f(2, 0, 0)));
    EXPECT_NEAR(1.0f, angleOf(pose.bones[0].rotation), 1e-5f);
}

TEST(R3Track, samplePoseBetweenSamplesInterpolates)
{
    PoseTrack const track = makeTrack();
    Pose const pose = samplePose(track, Time(1150000));

    EXPECT_TRUE(pose.bones[0].origin.isApprox(ase::Vector3f(2, 2, 0)));
    EXPECT_NEAR(0.75f, angleOf(pose.bones[0].rotation), 1e-5f);
}

TEST(R3Track, samplePoseClampsToEnds)
{
    PoseTrack const track = makeTrack();

    EXPECT_TRUE(samplePose(track, Time(0)).bones[0].origin.isZero());
    EXPECT_TRUE(samplePose(track, Time(9000000)).bones[0].origin.isApprox(
                ase::Vector3f(2, 4, 0)));
    EXPECT_TRUE(samplePose(track, track.end()).bones[0].origin.isApprox(
                ase::Vector3f(2, 4, 0)));
}

TEST(R3Track, emptyTrackGivesEmptyPose)
{
    EXPECT_TRUE(samplePose(PoseTrack(), Time(0)).bones.empty());
    EXPECT_TRUE(sampleBone(PoseTrack(), 0, Time(0)).origin.isZero());
}

TEST(R3Track, sampleBoneMatchesSamplePose)
{
    PoseTrack const track = makeTrack();

    BonePose const bone = sampleBone(track, 0, Time(1150000));
    EXPECT_TRUE(bone.origin.isApprox(ase::Vector3f(2, 2, 0)));

    BonePose const missing = sampleBone(track, 3, Time(1150000));
    EXPECT_TRUE(missing.origin.isZero());
    EXPECT_TRUE(missing.rotation.isApprox(Eigen::Quaternionf::Identity()));
}

TEST(R3Track, trajectoryFollowsPlayback)
{
    MutableSource<std::shared_ptr<PoseTrack const>> track(
            std::make_shared<PoseTrack const>(makeTrack()));
    Playback playback;
    playback.loop = false;
    playback.anchorTrack = Time(1000000);
    MutableSource<Playback> control(playback);

    Source<Pose> const pose = trajectory(track.source(), control.source());

    EXPECT_TRUE(pose.read(Time(50000)).bones[0].origin.isApprox(
                ase::Vector3f(1, 0, 0)));

    uint64_t const before = pose.version();
    control.set(pause(playback, Time(150000), Time(1000000), Time(1200000)));
    EXPECT_NE(before, pose.version());
    EXPECT_TRUE(pose.read(Time(900000)).bones[0].origin.isApprox(
                ase::Vector3f(2, 2, 0)));

    track.set(nullptr);
    EXPECT_TRUE(pose.read(Time(0)).bones.empty());
}
