#include <synthanim/search.h>
#include <synthanim/spline.h>
#include <synthanim/stability.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <limits>

namespace synthanim
{
    namespace
    {
        constexpr uint32_t kRobustIteration = 0xFFFFFFFFu;
        constexpr uint32_t kCommittedNoise = 0xFFFFFFFEu;
        constexpr int kObservedMarginStride = 10;

        double rolloutMargin(Model const& model,
            Terrain const& terrain,
            Workspace const& workspace,
            int stepsRun)
        {
            double result = std::numeric_limits<double>::max();
            for (int i = 0; i <= stepsRun; i += kObservedMarginStride)
            {
                Kinematics const kin = computeKinematics(model,
                    workspace.states[std::size_t(i)]);
                Support const support = supportOf(model, terrain, kin, 1e-3);
                if (!support.empty)
                {
                    result = std::min(result,
                        stabilityMargin(model, kin, support));
                }
            }
            return result;
        }
    } // namespace

    void BestTrajectory::publish(std::shared_ptr<Trajectory const> trajectory)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        trajectory_ = std::move(trajectory);
        version_.store(trajectory_ ? trajectory_->version : 0);
    }

    std::shared_ptr<Trajectory const> BestTrajectory::load() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return trajectory_;
    }

    uint64_t BestTrajectory::version() const
    {
        return version_.load();
    }

    RolloutPool::RolloutPool(int threads) :
        workspaces_(std::size_t(std::max(1, threads)))
    {
        for (int worker = 1; worker < int(workspaces_.size()); ++worker)
        {
            threads_.emplace_back(
                [this, worker]()
                {
                    workerLoop(worker);
                });
        }
    }

    RolloutPool::~RolloutPool()
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        wake_.notify_all();
        for (std::thread& thread : threads_)
            thread.join();
    }

    int RolloutPool::threadCount() const
    {
        return int(workspaces_.size());
    }

    void RolloutPool::parallelFor(int n,
        std::function<void(int index, Workspace&)> const& body)
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            body_ = &body;
            jobCount_ = n;
            nextJob_.store(0);
            busyWorkers_ = int(threads_.size());
            ++generation_;
        }
        wake_.notify_all();

        runJobs(0);

        std::unique_lock<std::mutex> lock(mutex_);
        done_.wait(lock,
            [this]()
            {
                return busyWorkers_ == 0;
            });
        body_ = nullptr;
    }

    void RolloutPool::workerLoop(int worker)
    {
        uint64_t seen = 0;
        std::unique_lock<std::mutex> lock(mutex_);
        while (true)
        {
            wake_.wait(lock,
                [&]()
                {
                    return stopping_ || generation_ != seen;
                });
            if (stopping_)
                return;
            seen = generation_;

            lock.unlock();
            runJobs(worker);
            lock.lock();
            if (--busyWorkers_ == 0)
                done_.notify_one();
        }
    }

    void RolloutPool::runJobs(int worker)
    {
        while (true)
        {
            int const index = nextJob_.fetch_add(1);
            if (index >= jobCount_)
                break;
            (*body_)(index, workspaces_[std::size_t(worker)]);
        }
    }

    Search::Search(Model model,
        Terrain terrain,
        Goal goal,
        CostWeights weights,
        SamplerConfig config,
        Proposal proposal,
        RolloutPool& pool,
        RolloutLog* log) :
        model_(model),
        terrain_(terrain),
        goal_(goal),
        weights_(weights),
        config_(config),
        proposal_(std::move(proposal)),
        pool_(pool),
        log_(log)
    {
        if (log_)
        {
            modelId_ = log_->writeModel(model_, terrain_);
        }
    }

    BestTrajectory const& Search::best() const
    {
        return best_;
    }

    std::vector<State> const& Search::committed() const
    {
        return committed_;
    }

    std::vector<Controls> const& Search::committedControls() const
    {
        return committedControls_;
    }

    CostTerms const& Search::committedCost() const
    {
        return committedCost_;
    }

    long long Search::stepCount() const
    {
        return stepCount_;
    }

    void Search::setRolloutObserver(
        std::function<void(RolloutSummary const&)> observer)
    {
        rolloutObserver_ = std::move(observer);
    }

    void Search::setPush(Push const& push)
    {
        conditions_.hasPush = true;
        conditions_.push = push;
    }

    void Search::setConditions(Conditions const& conditions)
    {
        conditions_ = conditions;
    }

    RolloutInput Search::makeInput(State const& start,
        ControlSpline const& spline,
        int steps,
        Push const* push) const
    {
        return { &model_,
            &terrain_,
            start,
            &spline,
            steps,
            config_.dt,
            &goal_,
            &weights_,
            push };
    }

    RolloutResult Search::score(RolloutInput const& input,
        int window,
        Workspace& workspace,
        int& simulated) const
    {
        int const samples = conditions_.robustSamples;
        if (samples <= 1)
        {
            RolloutResult const result = rollout(input, workspace);
            simulated = result.stepsRun;
            return result;
        }

        RolloutResult combined{};
        CostTerms sum{};
        int longest = 0;
        bool anyFell = false;
        simulated = 0;
        for (int k = 0; k < samples; ++k)
        {
            MotorNoiseState noise = startMotorNoise(seedFor(config_.seed,
                uint32_t(window),
                kRobustIteration,
                uint32_t(k)));
            RolloutInput noisy = input;
            noisy.noise = &conditions_.motorNoise;
            noisy.noiseState = &noise;
            RolloutResult const result = rollout(noisy, workspace);
            simulated += result.stepsRun;
            for (std::size_t t = 0; t < kTermCount; ++t)
            {
                sum.value[t] += result.cost.value[t];
            }
            sum.total += result.cost.total;
            if (k == 0 || result.cost.total > combined.cost.total)
            {
                combined = result;
            }
            longest = std::max(longest, result.stepsRun);
            anyFell = anyFell || result.fell;
        }
        if (conditions_.robustMode == RobustMode::Mean)
        {
            for (std::size_t t = 0; t < kTermCount; ++t)
            {
                combined.cost.value[t] = sum.value[t] / samples;
            }
            combined.cost.total = sum.total / samples;
        }
        combined.stepsRun = longest;
        combined.fell = anyFell;
        return combined;
    }

    void Search::publish(Workspace const& workspace,
        RolloutResult const& result)
    {
        auto trajectory = std::make_shared<Trajectory>();
        trajectory->dt = config_.dt;
        trajectory->states.reserve(committed_.size() + result.stepsRun);
        trajectory->states = committed_;
        trajectory->states.insert(trajectory->states.end(),
            workspace.states.begin() + 1,
            workspace.states.begin() + 1 + result.stepsRun);
        trajectory->cost = result.cost.total;
        trajectory->terms = result.cost;
        trajectory->version = best_.version() + 1;
        best_.publish(std::move(trajectory));
    }

    void Search::run(State const& start,
        double duration,
        std::function<void(IterationReport const&)> const& onIteration)
    {
        using Clock = std::chrono::steady_clock;

        double const dt = config_.dt;
        int const stepsPerKnot = int(std::lround(config_.knotSpacing / dt));
        int const horizonSteps = (config_.horizonKnots - 1) * stepsPerKnot;
        int const totalSteps = int(std::lround(duration / dt));

        committed_.assign(1, start);
        committedControls_.clear();
        committedControls_.reserve(std::size_t(totalSteps));
        committedCost_ = CostTerms{};
        committed_.reserve(std::size_t(totalSteps) + 1);
        slots_.resize(std::size_t(config_.samples));
        stepCount_ = 0;
        committedNoise_ = startMotorNoise(
            seedFor(config_.seed, kCommittedNoise, kCommittedNoise, 0));
        if (log_)
        {
            goalId_ = log_->writeGoal(goal_, weights_, conditions_);
            windowRecords_.reserve(
                std::size_t(1 + config_.iterations * config_.samples));
        }

        auto logRollout = [&](uint32_t window,
                              uint32_t iteration,
                              uint32_t sample,
                              bool improved,
                              State const& from,
                              ControlSpline const& spline,
                              RolloutResult const& result)
        {
            if (!log_)
            {
                return;
            }
            RolloutRecord record{};
            record.modelId = modelId_;
            record.goalId = goalId_;
            record.window = window;
            record.iteration = iteration;
            record.sample = sample;
            record.flags = (result.fell ? kRolloutFell : 0u)
                | (improved ? kRolloutImproved : 0u);
            record.start = from;
            record.spline = spline;
            record.dt = dt;
            record.steps = horizonSteps;
            record.stepsRun = result.stepsRun;
            record.cost = result.cost;
            record.end = result.end;
            windowRecords_.push_back(record);
        };

        ControlSpline previous{};
        bool hasPrevious = false;
        for (int window = 0; int(committed_.size()) - 1 < totalSteps; ++window)
        {
            State const windowStart = committed_.back();
            ProposalContext const context = { &model_,
                &windowStart,
                &goal_,
                &config_,
                windowStart.time,
                hasPrevious ? &previous : nullptr };
            ControlSpline best = proposal_(context);
            if (hasPrevious)
                best.knots[0] = evaluate(previous, windowStart.time);
            clampToLimits(model_, best);
            Push const* const actualPush =
                conditions_.hasPush ? &conditions_.push : nullptr;
            Push const* const known =
                knownPush(conditions_, windowStart.time, dt);
            int revealSteps = 0;
            if (actualPush && !known && conditions_.reactionDelay >= 0.0)
            {
                double const reveal =
                    actualPush->startTime + conditions_.reactionDelay;
                revealSteps =
                    int(std::lround((reveal - windowStart.time) / dt));
            }

            int simulated = 0;
            RolloutResult bestResult = score(
                makeInput(windowStart, best, horizonSteps, known),
                window,
                workspace_,
                simulated);
            stepCount_ += simulated;
            windowRecords_.clear();
            std::size_t finalRecord = 0;
            logRollout(window, 0, 0, false, windowStart, best, bestResult);
            if (rolloutObserver_)
            {
                rolloutObserver_({ window,
                    0,
                    0,
                    &windowStart,
                    bestResult.fell,
                    bestResult.stepsRun,
                    bestResult.cost.total,
                    rolloutMargin(model_,
                        terrain_,
                        workspace_,
                        bestResult.stepsRun) });
            }
            publish(workspace_, bestResult);

            for (int iteration = 0; iteration < config_.iterations; ++iteration)
            {
                auto const startTime = Clock::now();
                pool_.parallelFor(config_.samples,
                    [&](int index, Workspace& workspace)
                    {
                        Slot& slot = slots_[std::size_t(index)];
                        slot.spline = best;
                        Rng rng{ seedFor(config_.seed,
                            uint32_t(window),
                            uint32_t(iteration),
                            uint32_t(index + 1)) };
                        perturb(slot.spline, config_, index, rng);
                        clampToLimits(model_, slot.spline);
                        slot.result = score(makeInput(windowStart,
                                                slot.spline,
                                                horizonSteps,
                                                known),
                            window,
                            workspace,
                            slot.simulated);
                        slot.minMargin = rolloutObserver_
                            ? rolloutMargin(model_,
                                  terrain_,
                                  workspace,
                                  slot.result.stepsRun)
                            : 0.0;
                    });

                int chosen = -1;
                double bestCost = bestResult.cost.total;
                for (int i = 0; i < config_.samples; ++i)
                {
                    Slot const& slot = slots_[std::size_t(i)];
                    stepCount_ += slot.simulated;
                    if (slot.result.cost.total < bestCost)
                    {
                        chosen = i;
                        bestCost = slot.result.cost.total;
                    }
                }
                if (chosen >= 0)
                {
                    finalRecord = windowRecords_.size() + std::size_t(chosen);
                }
                for (int i = 0; i < config_.samples; ++i)
                {
                    Slot const& slot = slots_[std::size_t(i)];
                    logRollout(window,
                        iteration,
                        uint32_t(i + 1),
                        i == chosen,
                        windowStart,
                        slot.spline,
                        slot.result);
                    if (rolloutObserver_)
                    {
                        rolloutObserver_({ window,
                            iteration,
                            i + 1,
                            &windowStart,
                            slot.result.fell,
                            slot.result.stepsRun,
                            slot.result.cost.total,
                            slot.minMargin });
                    }
                }

                if (chosen >= 0)
                {
                    best = slots_[std::size_t(chosen)].spline;
                    bestResult = score(makeInput(windowStart,
                                           best,
                                           horizonSteps,
                                           known),
                        window,
                        workspace_,
                        simulated);
                    stepCount_ += simulated;
                    publish(workspace_, bestResult);
                }

                std::chrono::duration<double, std::milli> const elapsed =
                    Clock::now() - startTime;
                onIteration({ window,
                    iteration,
                    bestResult.cost.total,
                    bestResult.cost,
                    chosen >= 0,
                    elapsed.count() });
            }

            if (log_)
            {
                windowRecords_[finalRecord].flags |= kRolloutFinal;
                for (RolloutRecord const& record : windowRecords_)
                {
                    log_->writeRollout(record);
                }
            }

            int const remaining = totalSteps - (int(committed_.size()) - 1);
            int commit =
                std::min({ stepsPerKnot, remaining, bestResult.stepsRun });
            if (revealSteps > 0)
            {
                commit = std::min(commit, revealSteps);
            }
            if (commit <= 0)
            {
                break;
            }
            RolloutInput actual =
                makeInput(windowStart, best, commit, actualPush);
            actual.noise = &conditions_.motorNoise;
            actual.noiseState = &committedNoise_;
            RolloutResult const part = rollout(actual, workspace_);
            stepCount_ += part.stepsRun;
            committed_.insert(committed_.end(),
                workspace_.states.begin() + 1,
                workspace_.states.begin() + 1 + part.stepsRun);
            for (int i = 0; i < part.stepsRun; ++i)
            {
                committedControls_.push_back(
                    evaluate(best, workspace_.states[i].time));
            }
            for (std::size_t t = 0; t < kTermCount; ++t)
            {
                committedCost_.value[t] += part.cost.value[t];
            }
            committedCost_.total += part.cost.total;
            if (hasFallen(model_, terrain_, committed_.back()))
            {
                int const committedSteps = int(committed_.size()) - 1;
                double const fall =
                    weights_.fall * (totalSteps - committedSteps) * dt;
                committedCost_.value[std::size_t(Term::Fall)] += fall;
                committedCost_.total += fall;
                break;
            }
            previous = best;
            hasPrevious = true;
        }
    }
} // namespace synthanim
