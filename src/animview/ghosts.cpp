#include "ghosts.h"

#include <r3/batch.h>
#include <r3/material.h>
#include <r3/mesh.h>

#include <synthanim/rollout.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace animview
{
    namespace
    {
        struct GhostRow
        {
            std::shared_ptr<r3::PoseTrack const> track;
            size_t bone = 0;
        };

        std::vector<size_t> spread(size_t available, int count)
        {
            std::vector<size_t> ranks;
            if (available == 0 || count <= 0)
            {
                return ranks;
            }
            size_t const n = std::min(available, static_cast<size_t>(count));
            for (size_t i = 0; i < n; ++i)
            {
                size_t const rank = n == 1
                    ? 0
                    : static_cast<size_t>(std::llround(
                                static_cast<double>(i) * (available - 1)
                                / (n - 1)));
                ranks.push_back(rank);
            }
            return ranks;
        }

        int const maxSteps = 100000;

        bool close(double a, double b)
        {
            double const scale = std::max(std::abs(a), std::abs(b));
            return std::abs(a - b) <= std::max(1e-9, 1e-6 * scale);
        }

        bool sameEnd(
                synthanim::State const& a,
                synthanim::State const& b,
                int dofs)
        {
            if (!close(a.time, b.time))
            {
                return false;
            }
            for (int k = 0; k < dofs; ++k)
            {
                if (!close(a.q[k], b.q[k]) || !close(a.v[k], b.v[k]))
                {
                    return false;
                }
            }
            return true;
        }

        std::string name(synthanim::RolloutRecord const& record)
        {
            return "rollout " + std::to_string(record.iteration) + "/"
                + std::to_string(record.sample);
        }

        std::string checkRecord(
                synthanim::RolloutLogContents const& log,
                synthanim::RolloutRecord const& record)
        {
            if (record.modelId >= log.models.size()
                    || record.goalId >= log.goals.size())
            {
                return "names a missing model or goal";
            }
            if (record.steps < 1 || record.steps > maxSteps)
            {
                return "has " + std::to_string(record.steps)
                    + " steps, not 1 to " + std::to_string(maxSteps);
            }
            if (record.stepsRun < 0 || record.stepsRun > record.steps)
            {
                return "ran " + std::to_string(record.stepsRun)
                    + " of its " + std::to_string(record.steps) + " steps";
            }
            if (!(record.dt > 0.0) || !std::isfinite(record.dt))
            {
                return "has a time step that is not positive";
            }
            synthanim::ControlSpline const& spline = record.spline;
            if (spline.knotCount < 1
                    || spline.knotCount > synthanim::kMaxKnots)
            {
                return "has " + std::to_string(spline.knotCount)
                    + " knots, not 1 to "
                    + std::to_string(synthanim::kMaxKnots);
            }
            if (!(spline.spacing > 0.0) || !std::isfinite(spline.spacing))
            {
                return "has a knot spacing that is not positive";
            }
            synthanim::Model const& model = log.models[record.modelId].model;
            std::string const modelError = synthanim::validate(model);
            if (!modelError.empty())
            {
                return "has an invalid model: " + modelError;
            }
            std::string const goalError = synthanim::validate(
                    model,
                    log.goals[record.goalId].goal);
            if (!goalError.empty())
            {
                return "has an invalid goal: " + goalError;
            }
            return {};
        }

        bool cheaper(
                synthanim::RolloutRecord const* a,
                synthanim::RolloutRecord const* b)
        {
            bool const aNan = std::isnan(a->cost.total);
            bool const bNan = std::isnan(b->cost.total);
            if (aNan || bNan)
            {
                return !aNan && bNan;
            }
            return a->cost.total < b->cost.total;
        }
    } // anonymous namespace

    GhostPick pickGhosts(
            synthanim::RolloutLogContents const& log,
            int window,
            int count)
    {
        GhostPick pick;
        std::vector<synthanim::RolloutRecord const*> records;
        for (auto const& record : log.rollouts)
        {
            if (static_cast<int64_t>(record.window) != window)
            {
                continue;
            }
            std::string const error = checkRecord(log, record);
            if (!error.empty())
            {
                pick.error = name(record) + " " + error;
                return pick;
            }
            records.push_back(&record);
        }
        if (records.empty())
        {
            pick.error = "no rollouts for window " + std::to_string(window);
            return pick;
        }
        std::stable_sort(records.begin(), records.end(), cheaper);

        synthanim::Workspace workspace;
        for (size_t rank : spread(records.size(), count))
        {
            synthanim::RolloutRecord const& record = *records[rank];
            synthanim::ModelRecord const& model = log.models[record.modelId];
            synthanim::GoalRecord const& goal = log.goals[record.goalId];
            synthanim::RolloutInput const input = {
                &model.model,
                &model.terrain,
                record.start,
                &record.spline,
                record.steps,
                record.dt,
                &goal.goal,
                &goal.weights,
                synthanim::knownPush(goal.conditions,
                    record.start.time,
                    record.dt),
            };
            synthanim::RolloutResult const result =
                synthanim::rollout(input, workspace);
            if (result.stepsRun != record.stepsRun
                    || !sameEnd(
                        result.end,
                        record.end,
                        synthanim::dofCount(model.model)))
            {
                pick.skipped.push_back(
                        name(record)
                        + " does not reproduce its logged end state");
                continue;
            }

            Ghost ghost;
            ghost.rollout = static_cast<int>(&record - log.rollouts.data());
            ghost.states.assign(
                    workspace.states.begin(),
                    workspace.states.begin() + result.stepsRun + 1);
            ghost.dt = record.dt;
            ghost.cost = record.cost.total;
            ghost.fell = result.fell;
            pick.ghosts.push_back(std::move(ghost));
        }
        if (pick.ghosts.empty())
        {
            pick.error = "no picked rollout of window "
                + std::to_string(window) + " reproduces";
        }
        return pick;
    }

    GhostPick readGhosts(std::string const& path, int window, int count)
    {
        synthanim::RolloutLogContents log{};
        if (!synthanim::readRolloutLog(path, log))
        {
            GhostPick pick;
            pick.error = "cannot read rollout log " + path;
            uint32_t const version =
                synthanim::currentRolloutLogHeader().version;
            if (log.header.version != 0 && log.header.version != version)
            {
                pick.error += ": it is version "
                    + std::to_string(log.header.version)
                    + ", this build reads version "
                    + std::to_string(version);
            }
            return pick;
        }
        return pickGhosts(log, window, count);
    }

    std::shared_ptr<r3::Provider const> ghostSkeletons(
            r3::SkeletonShape const& shape,
            std::vector<std::shared_ptr<r3::PoseTrack const>> const& tracks,
            float alpha,
            r3::Source<r3::Time> clock)
    {
        auto rows = std::make_shared<std::vector<GhostRow>>();
        for (auto const& track : tracks)
        {
            for (size_t bone = 0; bone < shape.bones.size(); ++bone)
            {
                rows->push_back(GhostRow{ track, bone });
            }
        }

        auto const rule = [shape, alpha](GhostRow const& row, r3::Time t)
            -> std::optional<r3::ObjectData>
        {
            if (row.track->poses.empty()
                    || t < row.track->start
                    || t > row.track->end())
            {
                return std::nullopt;
            }
            r3::ObjectData object = r3::boneObject(
                    shape.bones[row.bone],
                    r3::sampleBone(*row.track, row.bone, t));
            object.color.w() = alpha;
            return object;
        };

        return r3::batch(
                r3::constant(
                    std::shared_ptr<std::vector<GhostRow> const>(
                        std::move(rows))),
                rule,
                r3::boneMesh(),
                r3::ghostMaterial(),
                std::move(clock));
    }
} // namespace animview
