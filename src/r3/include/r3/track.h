#pragma once

#include "playback.h"
#include "skeleton.h"
#include "source.h"

#include "r3visibility.h"

#include <cstddef>
#include <memory>
#include <vector>

namespace r3
{
    /**
     * @brief Poses sampled every @c step from track time @c start.
     */
    struct PoseTrack
    {
        Time start{ 0 };
        Time step{ 1000 };
        std::vector<Pose> poses;

        /**
         * @brief The time of the last pose; @c start when there is none.
         */
        R3_EXPORT Time end() const;
    };

    /**
     * @brief The pose a fraction @p t of the way from @p a to @p b.
     *
     * Origins are interpolated linearly and rotations along the shortest
     * arc. A bone only one pose has is taken as the identity in the
     * other.
     */
    R3_EXPORT Pose interpolate(Pose const& a, Pose const& b, float t);

    /**
     * @brief The pose of @p track at track time @p time, interpolated
     * between the samples around it.
     *
     * Times outside the track give its first or last pose. An empty track
     * gives an empty pose.
     */
    R3_EXPORT Pose samplePose(PoseTrack const& track, Time time);

    /**
     * @brief Bone @p bone of samplePose(@p track, @p time); the identity
     * when the samples do not have it.
     */
    R3_EXPORT BonePose sampleBone(
            PoseTrack const& track,
            size_t bone,
            Time time);

    /**
     * @brief The pose of the track @p track reads, at the track time
     * @p playback shows at each frame time.
     *
     * A null track gives an empty pose.
     */
    R3_EXPORT Source<Pose> trajectory(
            Source<std::shared_ptr<PoseTrack const>> track,
            Source<Playback> playback);
} // namespace r3
