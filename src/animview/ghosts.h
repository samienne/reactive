#pragma once

#include <r3/provider.h>
#include <r3/skeleton.h>
#include <r3/source.h>
#include <r3/track.h>

#include <synthanim/rolloutlog.h>
#include <synthanim/state.h>

#include <memory>
#include <string>
#include <vector>

namespace animview
{
    /**
     * @brief A logged rollout, simulated again from its record.
     */
    struct Ghost
    {
        /**
         * @brief The rollout's index in its log, unique within a pick.
         */
        int rollout = 0;
        std::vector<synthanim::State> states;
        double dt = 0.0;
        double cost = 0.0;
        bool fell = false;
    };

    /**
     * @brief The ghosts picked from a rollout log, or why there are none.
     */
    struct GhostPick
    {
        std::vector<Ghost> ghosts;

        /**
         * @brief One line per picked rollout that did not reproduce its
         * logged end state and was left out.
         */
        std::vector<std::string> skipped;

        /**
         * @brief Set when the log or the window is unusable or no picked
         * rollout reproduces.
         */
        std::string error;
    };

    /**
     * @brief Up to @p count rollouts of window @p window of @p log, spread
     * evenly over the window's cost ranking from its best to its worst.
     *
     * Each is simulated again from its record's start state and control
     * spline and kept when its end state matches the logged one within a
     * relative 1e-6 or an absolute 1e-9 per value. A record with steps
     * outside [1, 100000], stepsRun outside [0, steps], a dt that is not
     * positive, a spline outside [1, kMaxKnots] knots or with a spacing
     * that is not positive, or an invalid model or goal rejects the
     * window. A NaN cost ranks last.
     */
    GhostPick pickGhosts(
            synthanim::RolloutLogContents const& log,
            int window,
            int count);

    /**
     * @brief pickGhosts() of the rollout log at @p path.
     */
    GhostPick readGhosts(std::string const& path, int window, int count);

    /**
     * @brief Draws the bones of @p shape at each track's pose, faintly,
     * with ghostMaterial() at opacity @p alpha.
     *
     * The tracks are sampled at the track time @p clock reads; a track
     * shows nothing outside its own time range.
     */
    std::shared_ptr<r3::Provider const> ghostSkeletons(
            r3::SkeletonShape const& shape,
            std::vector<std::shared_ptr<r3::PoseTrack const>> const& tracks,
            float alpha,
            r3::Source<r3::Time> clock);
} // namespace animview
