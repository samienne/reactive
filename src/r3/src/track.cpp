#include "r3/track.h"

#include <algorithm>
#include <utility>

namespace r3
{

namespace
{
    BonePose boneOf(Pose const& pose, size_t bone)
    {
        return bone < pose.bones.size() ? pose.bones[bone] : BonePose();
    }

    BonePose interpolateBone(BonePose const& a, BonePose const& b, float t)
    {
        BonePose result;
        result.origin = a.origin + (b.origin - a.origin) * t;
        result.rotation = a.rotation.slerp(t, b.rotation);
        return result;
    }

    struct Span
    {
        size_t index = 0;
        float fraction = 0.0f;
    };

    // The sample at or before time and how far time is towards the next.
    Span spanAt(PoseTrack const& track, Time time)
    {
        if (track.poses.size() < 2 || track.step <= Time(0))
        {
            return {};
        }

        Time const offset = std::clamp(
                time - track.start,
                Time(0),
                track.end() - track.start);
        auto const index = static_cast<size_t>(offset / track.step);
        if (index + 1 >= track.poses.size())
        {
            return { track.poses.size() - 1, 0.0f };
        }

        Time const into = offset - track.step * static_cast<int64_t>(index);
        return {
            index,
            static_cast<float>(into.count())
                / static_cast<float>(track.step.count()),
        };
    }
} // anonymous namespace

Time PoseTrack::end() const
{
    if (poses.empty())
    {
        return start;
    }
    return start + step * static_cast<int64_t>(poses.size() - 1);
}

Pose interpolate(Pose const& a, Pose const& b, float t)
{
    Pose result;
    size_t const count = std::max(a.bones.size(), b.bones.size());
    result.bones.reserve(count);
    for (size_t i = 0; i < count; ++i)
    {
        result.bones.push_back(
                interpolateBone(boneOf(a, i), boneOf(b, i), t));
    }
    return result;
}

Pose samplePose(PoseTrack const& track, Time time)
{
    if (track.poses.empty())
    {
        return {};
    }

    Span const span = spanAt(track, time);
    if (span.fraction == 0.0f)
    {
        return track.poses[span.index];
    }
    return interpolate(
            track.poses[span.index],
            track.poses[span.index + 1],
            span.fraction);
}

BonePose sampleBone(PoseTrack const& track, size_t bone, Time time)
{
    if (track.poses.empty())
    {
        return {};
    }

    Span const span = spanAt(track, time);
    BonePose const a = boneOf(track.poses[span.index], bone);
    if (span.fraction == 0.0f)
    {
        return a;
    }
    return interpolateBone(
            a,
            boneOf(track.poses[span.index + 1], bone),
            span.fraction);
}

Source<Pose> trajectory(
        Source<std::shared_ptr<PoseTrack const>> track,
        Source<Playback> playback)
{
    return map(
            [](Time frame,
                std::shared_ptr<PoseTrack const> const& track,
                Playback const& playback)
            {
                if (!track)
                {
                    return Pose();
                }
                return samplePose(
                        *track,
                        playbackTime(
                            playback,
                            frame,
                            track->start,
                            track->end()));
            },
            std::move(track),
            std::move(playback));
}

} // namespace r3
