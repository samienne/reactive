#pragma once

#include "conditions.h"
#include "cost.h"
#include "model.h"
#include "rollout.h"
#include "rolloutlog.h"
#include "sampler.h"
#include "terrain.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace synthanim
{
    /**
     * @brief A simulated motion.
     *
     * States every dt seconds, and the cost it was selected with.
     */
    struct Trajectory
    {
        double dt;
        std::vector<State> states;
        double cost;
        CostTerms terms;
        uint64_t version;
    };

    /**
     * @brief The latest best trajectory.
     *
     * Published by the search thread and readable from any thread. A loaded
     * trajectory never changes.
     */
    class BestTrajectory
    {
    public:
        /**
         * @brief Replaces the current trajectory.
         */
        void publish(std::shared_ptr<Trajectory const> trajectory);

        /**
         * @brief The current trajectory; null before the first publish.
         */
        std::shared_ptr<Trajectory const> load() const;

        /**
         * @brief Number of publishes so far; cheap to poll.
         */
        uint64_t version() const;

    private:
        mutable std::mutex mutex_;
        std::shared_ptr<Trajectory const> trajectory_;
        std::atomic<uint64_t> version_{ 0 };
    };

    /**
     * @brief Runs indexed jobs on a fixed set of threads.
     *
     * The caller's thread is one of them; each has its own Workspace.
     */
    class RolloutPool
    {
    public:
        explicit RolloutPool(int threads);
        ~RolloutPool();

        RolloutPool(RolloutPool const&) = delete;
        RolloutPool& operator=(RolloutPool const&) = delete;

        int threadCount() const;

        /**
         * @brief Calls body(i, workspace) for every i in [0, n) and returns
         * when all calls have finished. Not reentrant.
         */
        void parallelFor(int n,
            std::function<void(int index, Workspace&)> const& body);

    private:
        void workerLoop(int worker);
        void runJobs(int worker);

        std::vector<std::thread> threads_;
        std::vector<Workspace> workspaces_;
        std::mutex mutex_;
        std::condition_variable wake_;
        std::condition_variable done_;
        std::function<void(int, Workspace&)> const* body_ = nullptr;
        int jobCount_ = 0;
        std::atomic<int> nextJob_{ 0 };
        int busyWorkers_ = 0;
        uint64_t generation_ = 0;
        bool stopping_ = false;
    };

    /**
     * @brief The state of the search after one iteration.
     *
     * improved is true when a sample of this iteration beat the window's
     * best so far.
     */
    struct IterationReport
    {
        int window;
        int iteration;
        double bestCost;
        CostTerms bestTerms;
        bool improved;
        double milliseconds;
    };

    /**
     * @brief One sampled rollout of a search, as seen by an observer.
     *
     * Sample 0 of iteration 0 is the window's proposal. minMargin is the
     * smallest stability margin of every tenth state. With a robust
     * evaluation cost combines the realisations, and fell, stepsRun and
     * minMargin are realisation 0's.
     */
    struct RolloutSummary
    {
        int window;
        int iteration;
        int sample;
        State const* start;
        bool fell;
        int stepsRun;
        double cost;
        double minMargin;
    };

    /**
     * @brief Searches for joint controls that achieve a Goal.
     *
     * The motion is committed in windows of one knot spacing, each the
     * start of the best rollout found for that window.
     */
    class Search
    {
    public:
        /**
         * @brief A search of the model on the terrain.
         *
         * @param log When not null, receives every rollout; it must
         * outlive the search.
         */
        Search(Model model,
            Terrain terrain,
            Goal goal,
            CostWeights weights,
            SamplerConfig config,
            Proposal proposal,
            RolloutPool& pool,
            RolloutLog* log);

        /**
         * @brief Pushes the committed motion with push.
         *
         * Only windows that start after the push's start time roll out
         * with it, so the search reacts to the push but cannot foresee it.
         */
        void setPush(Push const& push);

        /**
         * @brief Sets the disturbances and what the planner knows of them.
         *
         * With a reaction delay, the window in which the planner learns of
         * the push is cut short so that the next one starts at that time.
         */
        void setConditions(Conditions const& conditions);

        /**
         * @brief Searches from start for duration seconds of motion.
         *
         * Calls onIteration after every iteration. Stops early when the last
         * committed state has fallen.
         */
        void run(State const& start,
            double duration,
            std::function<void(IterationReport const&)> const& onIteration);

        /**
         * @brief The committed states plus the current window's best.
         */
        BestTrajectory const& best() const;

        /**
         * @brief The states committed by the last run, one per dt.
         */
        std::vector<State> const& committed() const;

        /**
         * @brief The controls of the last run, one per committed step.
         *
         * Element i drove the step from committed()[i].
         */
        std::vector<Controls> const& committedControls() const;

        /**
         * @brief Cost of the committed motion of the last run.
         *
         * The sum over windows of each window's committed steps rolled out
         * on their own: smoothness covers that window's whole spline,
         * torqueRate skips its first step, and a fall is charged up to the
         * run's duration. It compares runs of the same task and duration.
         */
        CostTerms const& committedCost() const;

        /**
         * @brief Total simulation steps taken by the last run.
         */
        long long stepCount() const;

        /**
         * @brief Calls observer with every sampled rollout, on the thread
         * that runs the search.
         *
         * An observer adds the margin computation to every rollout.
         */
        void setRolloutObserver(
            std::function<void(RolloutSummary const&)> observer);

    private:
        struct alignas(64) Slot
        {
            ControlSpline spline;
            RolloutResult result;
            int simulated;
            int longest;
            double minMargin;
        };

        RolloutInput makeInput(State const& start,
            ControlSpline const& spline,
            int steps,
            Push const* push) const;
        RolloutResult score(RolloutInput const& input,
            int window,
            Workspace& workspace,
            int& simulated,
            int& longest) const;
        void publish(Workspace const& workspace, RolloutResult const& result);

        Model model_;
        Terrain terrain_;
        Goal goal_;
        CostWeights weights_;
        SamplerConfig config_;
        Proposal proposal_;
        RolloutPool& pool_;
        RolloutLog* log_;
        std::function<void(RolloutSummary const&)> rolloutObserver_;
        Conditions conditions_;
        MotorNoiseState committedNoise_{};
        uint32_t modelId_ = 0;
        uint32_t goalId_ = 0;
        BestTrajectory best_;
        std::vector<State> committed_;
        std::vector<Controls> committedControls_;
        CostTerms committedCost_{};
        std::vector<Slot> slots_;
        std::vector<RolloutRecord> windowRecords_;
        Workspace workspace_;
        long long stepCount_ = 0;
    };
} // namespace synthanim
