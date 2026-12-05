#include "testmodels.h"

#include <gtest/gtest.h>
#include <synthanim/cost.h>
#include <synthanim/random.h>
#include <synthanim/rollout.h>
#include <synthanim/rolloutlog.h>
#include <synthanim/sampler.h>
#include <synthanim/search.h>
#include <synthanim/spline.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace synthanim;

namespace
{
    struct SmallSearch
    {
        Model model = makeHumanBiped();
        Terrain terrain = flatTerrain();
        State start = test::settledState(model, terrain, 0.2);
        Goal goal = {
            centerOfMass(model, restState(model, terrain)).y, -1, 0.0, 0.0
        };
        CostWeights weights;
        SamplerConfig config = makeConfig();

        RolloutInput input(ControlSpline const& spline, int steps) const
        {
            return { &model,
                &terrain,
                start,
                &spline,
                steps,
                0.001,
                &goal,
                &weights,
                nullptr };
        }

        static SamplerConfig makeConfig()
        {
            SamplerConfig config;
            config.samples = 8;
            config.iterations = 2;
            config.horizonKnots = 4;
            config.seed = 5;
            return config;
        }

        std::string runLogged(std::string const& path) const
        {
            {
                RolloutLog log(path);
                RolloutPool pool(2);
                Search search(model,
                    terrain,
                    goal,
                    weights,
                    config,
                    shiftedBestProposal,
                    pool,
                    &log);
                search.run(start,
                    0.1,
                    [](IterationReport const&)
                    {
                    });
            }
            return readFile(path);
        }

        static std::string readFile(std::string const& path)
        {
            std::ifstream in(path, std::ios::binary);
            return { std::istreambuf_iterator<char>(in),
                std::istreambuf_iterator<char>() };
        }
    };
} // namespace

TEST(SynthanimSpline, passesThroughKnotsAndHoldsEnds)
{
    ControlSpline spline{};
    spline.t0 = 1.0;
    spline.spacing = 0.1;
    spline.knotCount = 4;
    for (int i = 0; i < 4; ++i)
        spline.knots[i].target[0] = i * i;

    for (int i = 0; i < 4; ++i)
        EXPECT_NEAR(i * i, evaluate(spline, 1.0 + 0.1 * i).target[0], 1e-12);
    EXPECT_EQ(0.0, evaluate(spline, 0.0).target[0]);
    EXPECT_EQ(9.0, evaluate(spline, 5.0).target[0]);
}

TEST(SynthanimRandom, normalHasUnitVariance)
{
    Rng rng{ seedFor(1, 2, 3, 4) };
    double sum = 0.0;
    double squares = 0.0;
    int const n = 100000;
    for (int i = 0; i < n; ++i)
    {
        double const x = rng.normal();
        sum += x;
        squares += x * x;
    }
    EXPECT_NEAR(0.0, sum / n, 0.02);
    EXPECT_NEAR(1.0, squares / n, 0.02);
    EXPECT_NE(seedFor(1, 2, 3, 4), seedFor(1, 2, 3, 5));
    EXPECT_NE(seedFor(1, 2, 3, 4), seedFor(1, 3, 2, 4));
}

TEST(SynthanimRollout, standingRestRolloutIsCheapAndUpright)
{
    SmallSearch s;
    SamplerConfig config;
    ProposalContext const context = { &s.model,
        &s.start,
        &s.goal,
        &config,
        s.start.time,
        nullptr };
    ControlSpline const spline = restProposal(context);
    Workspace workspace;
    RolloutResult const result = rollout(s.input(spline, 800), workspace);

    EXPECT_FALSE(result.fell);
    EXPECT_EQ(800, result.stepsRun);
    EXPECT_LT(result.cost.total, 1.0);
    EXPECT_EQ(0,
        std::memcmp(&workspace.states[800], &result.end, sizeof(State)));
}

TEST(SynthanimRollout, fallIsCharged)
{
    SmallSearch s;
    SamplerConfig config;
    ProposalContext const context = { &s.model,
        &s.start,
        &s.goal,
        &config,
        s.start.time,
        nullptr };
    ControlSpline spline = restProposal(context);
    for (int i = 0; i < spline.knotCount; ++i)
    {
        spline.knots[i].target[kKneeL] = -2.0;
        spline.knots[i].target[kKneeR] = -2.0;
    }
    Workspace workspace;
    RolloutResult const result = rollout(s.input(spline, 3000), workspace);

    EXPECT_TRUE(result.fell);
    EXPECT_LT(result.stepsRun, 3000);
    EXPECT_GT(result.cost.value[std::size_t(Term::Fall)], 0.0);
}

TEST(SynthanimCost, stanceTermsChargeOnlyTheStanceFoot)
{
    SmallSearch s;
    s.goal.stepFoot = 1;
    s.weights.stanceFlat = 1.0;
    s.weights.stanceMotion = 1.0;
    int const rootDofs = 3;
    auto stance = [&](State const& state)
    {
        CostAccumulator cost(s.model, s.terrain, s.goal, s.weights);
        cost.addStep(state, StepInfo{}, 0.001);
        auto const& value = cost.terms().value;
        return std::make_pair(value[std::size_t(Term::StanceFlat)],
            value[std::size_t(Term::StanceMotion)]);
    };

    State still = s.start;
    still.v.fill(0.0);
    EXPECT_EQ(0.0, stance(still).first);
    EXPECT_EQ(0.0, stance(still).second);

    State stepFootUp = still;
    stepFootUp.q[rootDofs + kHipR] += 0.5;
    EXPECT_EQ(0.0, stance(stepFootUp).first);

    State stanceFootUp = still;
    stanceFootUp.q[rootDofs + kHipL] += 0.5;
    EXPECT_GT(stance(stanceFootUp).first, 0.0);

    State moving = still;
    moving.v[0] = 1.0;
    EXPECT_NEAR(2.0 * 0.001, stance(moving).second, 1e-12);
}

TEST(SynthanimCost, torqueRateChargesChangeFromTheSecondStep)
{
    SmallSearch s;
    s.weights.torqueRate = 1.0;
    CostAccumulator cost(s.model, s.terrain, s.goal, s.weights);
    StepInfo info{};
    info.actuatorTorque[kKneeL] = s.model.joints[kKneeL].strength;
    cost.addStep(s.start, info, 0.001);
    EXPECT_EQ(0.0, cost.terms().value[std::size_t(Term::TorqueRate)]);

    info.actuatorTorque[kKneeL] = 0.0;
    cost.addStep(s.start, info, 0.001);
    EXPECT_NEAR(1000.0,
        cost.terms().value[std::size_t(Term::TorqueRate)],
        1e-6);
}

TEST(SynthanimCost, swingFootPassesFromStepToCloseFoot)
{
    Goal goal = { 1.0, 1, 0.0, 0.0 };
    EXPECT_EQ(1, swingFoot(goal, 0.0));
    EXPECT_EQ(1, swingFoot(goal, 5.0));

    goal.closeFoot = 0;
    goal.closeStartTime = 1.0;
    goal.closeGoalTime = 2.0;
    EXPECT_EQ(1, swingFoot(goal, 0.999));
    EXPECT_EQ(0, swingFoot(goal, 1.0));
    EXPECT_EQ(0, swingFoot(goal, 1.999));
    EXPECT_EQ(-1, swingFoot(goal, 2.0));
}

TEST(SynthanimCost, validateRejectsInconsistentGoals)
{
    Model const model = makeHumanBiped();
    Goal goal = { 1.0, 1, 0.0, 0.0 };
    EXPECT_EQ("", validate(model, goal));
    goal.closeFoot = 0;
    goal.closeStartTime = 1.0;
    goal.closeGoalTime = 1.0;
    EXPECT_EQ("", validate(model, goal));

    Goal same = goal;
    same.closeFoot = 1;
    EXPECT_NE("", validate(model, same));
    Goal late = goal;
    late.closeStartTime = 1.5;
    EXPECT_NE("", validate(model, late));
    Goal missing = goal;
    missing.stepFoot = 2;
    EXPECT_NE("", validate(model, missing));
    missing = goal;
    missing.closeFoot = -2;
    EXPECT_NE("", validate(model, missing));
}

TEST(SynthanimCost, closingStepMovesTheStanceTerms)
{
    SmallSearch s;
    s.goal.stepFoot = 1;
    s.goal.closeFoot = 0;
    s.goal.closeStartTime = 1.0;
    s.goal.closeGoalTime = 2.0;
    s.weights.stanceFlat = 1.0;
    int const rootDofs = 3;
    auto flat = [&](State state, int hip, double time)
    {
        state.v.fill(0.0);
        state.q[rootDofs + hip] += 0.5;
        state.time = time;
        CostAccumulator cost(s.model, s.terrain, s.goal, s.weights);
        cost.addStep(state, StepInfo{}, 0.001);
        return cost.terms().value[std::size_t(Term::StanceFlat)];
    };

    EXPECT_EQ(0.0, flat(s.start, kHipR, 0.5));
    EXPECT_GT(flat(s.start, kHipL, 0.5), 0.0);
    EXPECT_EQ(0.0, flat(s.start, kHipL, 1.5));
    EXPECT_GT(flat(s.start, kHipR, 1.5), 0.0);
    EXPECT_GT(flat(s.start, kHipL, 2.5), 0.0);
    EXPECT_GT(flat(s.start, kHipR, 2.5), 0.0);
}

TEST(SynthanimCost, closeGoalChargesTheCloseFootFromItsTime)
{
    SmallSearch s;
    s.goal.closeFoot = 0;
    s.goal.closeStartTime = 1.0;
    s.goal.closeGoalTime = 2.0;
    s.goal.closeGoalX =
        pointPosition(s.model, s.start, s.model.contacts[0]).x + 0.1;
    s.weights.closeGoal = 1.0;
    auto close = [&](double time)
    {
        State state = s.start;
        state.time = time;
        CostAccumulator cost(s.model, s.terrain, s.goal, s.weights);
        cost.addStep(state, StepInfo{}, 0.001);
        return cost.terms().value[std::size_t(Term::CloseGoal)];
    };

    EXPECT_EQ(0.0, close(1.5));
    EXPECT_NEAR(0.01 * 0.001, close(2.0), 1e-9);
}

namespace
{
    struct SettleCase
    {
        SmallSearch s;
        State state;

        SettleCase()
        {
            s.goal.closeFoot = 0;
            s.goal.closeStartTime = 1.0;
            s.goal.closeGoalTime = 2.0;
            s.goal.settleTime = 2.0;
            s.weights.settle = 1.0;
            state = s.start;
            state.v.fill(0.0);
            state.q[2] = 0.3;
            state.v[0] = 0.2;
        }

        CostTerms terms(double time)
        {
            state.time = time;
            CostAccumulator cost(s.model, s.terrain, s.goal, s.weights);
            cost.addStep(state, StepInfo{}, 0.001);
            return cost.terms();
        }

        double offset() const
        {
            auto x = [&](int contact)
            {
                BodyPoint const& point = s.model.contacts[contact];
                return pointPosition(s.model, state, point).x;
            };
            double const rear = std::max(x(footContact(0, kHeelContact)),
                x(footContact(1, kHeelContact)));
            double const front = std::min(x(footContact(0, kToeTipContact)),
                x(footContact(1, kToeTipContact)));
            double const inset = 0.4 * (front - rear);
            double const comX = centerOfMass(s.model, state).x;
            return comX - std::clamp(comX, rear + inset, front - inset);
        }
    };

    double termValue(CostTerms const& terms, Term term)
    {
        return terms.value[std::size_t(term)];
    }
} // namespace

TEST(SynthanimCost, settleRisesFromTheSettleTime)
{
    SettleCase c;
    EXPECT_EQ(0.0, termValue(c.terms(2.0), Term::Settle));

    double const half =
        termValue(c.terms(2.0 + 0.5 * kSettleRamp), Term::Settle);
    CostTerms const after = c.terms(2.0 + kSettleRamp);
    double const offset = c.offset();
    double const drift = kSettleTime * 0.2;
    double const lean = kSettleLength * 0.3;
    EXPECT_GT(std::abs(offset), 0.0);
    EXPECT_NEAR(0.001 * (offset * offset + drift * drift + lean * lean),
        termValue(after, Term::Settle),
        1e-12);
    EXPECT_NEAR(0.5 * termValue(after, Term::Settle), half, 1e-12);

    SettleCase off;
    off.s.weights.settle = 0.0;
    CostTerms const unsettled = off.terms(2.0 + kSettleRamp);
    EXPECT_EQ(unsettled.value[std::size_t(Term::ComOverSupport)],
        termValue(after, Term::ComOverSupport));
    EXPECT_EQ(unsettled.value[std::size_t(Term::ComVelocity)],
        termValue(after, Term::ComVelocity));
    EXPECT_EQ(unsettled.value[std::size_t(Term::Upright)],
        termValue(after, Term::Upright));
}

TEST(SynthanimCost, settleNeedsAWeight)
{
    SettleCase c;
    c.s.weights.settle = 0.0;
    EXPECT_EQ(0.0, termValue(c.terms(3.0), Term::Settle));
}

TEST(SynthanimCost, settleChargesAStandWithoutSteps)
{
    SettleCase stand;
    stand.s.goal.closeFoot = -1;
    stand.s.goal.stepFoot = -1;
    SettleCase close;
    EXPECT_EQ(0.0, termValue(stand.terms(1.9), Term::Settle));
    EXPECT_GT(termValue(stand.terms(3.0), Term::Settle), 0.0);
    EXPECT_EQ(termValue(close.terms(3.0), Term::Settle),
        termValue(stand.terms(3.0), Term::Settle));
}

TEST(SynthanimSearch, committedCostCoversTheCommittedStates)
{
    SmallSearch s;
    RolloutPool pool(2);
    Search search(s.model,
        s.terrain,
        s.goal,
        s.weights,
        s.config,
        shiftedBestProposal,
        pool,
        nullptr);
    search.run(s.start,
        0.3,
        [](IterationReport const&)
        {
        });

    std::vector<State> const& states = search.committed();
    double expected = 0.0;
    for (std::size_t i = 1; i < states.size(); ++i)
    {
        double const height =
            centerOfMass(s.model, computeKinematics(s.model, states[i])).y
            - s.goal.standHeight;
        expected += s.weights.comHeight * 0.001 * height * height;
    }
    CostTerms const& cost = search.committedCost();
    EXPECT_GT(expected, 0.0);
    EXPECT_NEAR(expected,
        cost.value[std::size_t(Term::ComHeight)],
        1e-12 + 1e-9 * expected);
    EXPECT_GT(cost.total, 0.0);
}

TEST(SynthanimSearch, noisyReplayReachesTheCommittedStates)
{
    SmallSearch s;
    Conditions conditions;
    conditions.hasPush = true;
    conditions.push = { 0, { 60.0, 0.0 }, s.start.time + 0.05, 0.05 };
    conditions.motorNoise.scale = 0.1;
    conditions.noiseSeed = 7;
    RolloutPool pool(2);
    Search search(s.model,
        s.terrain,
        s.goal,
        s.weights,
        s.config,
        shiftedBestProposal,
        pool,
        nullptr);
    search.setConditions(conditions);
    search.run(s.start,
        0.15,
        [](IterationReport const&)
        {
        });

    std::vector<State> const& states = search.committed();
    std::vector<Controls> const& controls = search.committedControls();
    ASSERT_GT(states.size(), 50u);
    ASSERT_EQ(states.size() - 1, controls.size());
    EXPECT_NE(0.0, s.start.time);
    MotorNoiseState noise = startCommittedNoise(conditions);
    State state = states.front();
    for (std::size_t i = 0; i < controls.size(); ++i)
    {
        state = noisyStep(s.model,
            s.terrain,
            state,
            controls[i],
            0.001,
            conditions.motorNoise,
            noise,
            nullptr,
            &conditions.push);
        ASSERT_EQ(0, std::memcmp(&state, &states[i + 1], sizeof(State)))
            << "step " << i;
    }
}

TEST(SynthanimSearch, resultDoesNotDependOnThreadCount)
{
    SmallSearch s;
    auto leaning = [](ProposalContext const& context)
    {
        ControlSpline spline = restProposal(context);
        for (int i = 0; i < spline.knotCount; ++i)
        {
            spline.knots[i].target[kHipL] += 0.4;
            spline.knots[i].target[kHipR] += 0.4;
        }
        return spline;
    };
    auto runWith = [&](int threads)
    {
        RolloutPool pool(threads);
        Search search(s.model,
            s.terrain,
            s.goal,
            s.weights,
            s.config,
            leaning,
            pool,
            nullptr);
        int improvements = 0;
        search.run(s.start,
            0.2,
            [&](IterationReport const& report)
            {
                improvements += report.improved ? 1 : 0;
            });
        auto const best = search.best().load();
        EXPECT_EQ(201u, search.committed().size());
        EXPECT_GT(improvements, 0);
        return std::make_pair(best->cost, search.committed().back());
    };

    auto const one = runWith(1);
    auto const four = runWith(4);
    EXPECT_EQ(0, std::memcmp(&one.first, &four.first, sizeof(double)));
    EXPECT_EQ(0, std::memcmp(&one.second, &four.second, sizeof(State)));
}

TEST(SynthanimSearch, logRoundTripsAndRegeneratesRollouts)
{
    SmallSearch s;
    s.goal.stepFoot = 1;
    s.goal.footGoalX = 0.2;
    s.goal.footGoalTime = 0.04;
    s.goal.closeFoot = 0;
    s.goal.closeGoalX = 0.3;
    s.goal.closeStartTime = 0.05;
    s.goal.closeGoalTime = 0.08;
    s.goal.settleTime = 0.06;
    s.weights.footGoal = 3.0;
    s.weights.closeGoal = 7.0;
    s.weights.torqueRate = 0.002;
    s.weights.settle = 11.0;
    std::string const path = testing::TempDir() + "synthanim_log_test.bin";
    {
        RolloutLog log(path);
        ASSERT_TRUE(log.isOpen());
        RolloutPool pool(2);
        Search search(s.model,
            s.terrain,
            s.goal,
            s.weights,
            s.config,
            shiftedBestProposal,
            pool,
            &log);
        search.run(s.start,
            0.1,
            [](IterationReport const&)
            {
            });
    }

    RolloutLogContents contents;
    ASSERT_TRUE(readRolloutLog(path, contents));
    std::remove(path.c_str());
    ASSERT_EQ(1u, contents.models.size());
    ASSERT_EQ(1u, contents.goals.size());
    ASSERT_EQ(std::size_t(1 + s.config.iterations * s.config.samples),
        contents.rollouts.size());

    RolloutRecord const* picked = nullptr;
    for (RolloutRecord const& record : contents.rollouts)
    {
        if (record.flags & kRolloutFinal)
        {
            EXPECT_EQ(nullptr, picked);
            picked = &record;
        }
        EXPECT_LE(record.stepsRun, record.steps);
    }
    ASSERT_NE(nullptr, picked);
    EXPECT_TRUE(picked->sample == 0 || (picked->flags & kRolloutImproved));

    RolloutRecord const& record = *picked;
    ModelRecord const& model = contents.models[record.modelId];
    GoalRecord const& goal = contents.goals[record.goalId];
    EXPECT_EQ(s.goal.standHeight, goal.goal.standHeight);
    EXPECT_EQ(s.goal.stepFoot, goal.goal.stepFoot);
    EXPECT_EQ(s.goal.footGoalX, goal.goal.footGoalX);
    EXPECT_EQ(s.goal.footGoalTime, goal.goal.footGoalTime);
    EXPECT_EQ(s.goal.closeFoot, goal.goal.closeFoot);
    EXPECT_EQ(s.goal.closeGoalX, goal.goal.closeGoalX);
    EXPECT_EQ(s.goal.closeStartTime, goal.goal.closeStartTime);
    EXPECT_EQ(s.goal.closeGoalTime, goal.goal.closeGoalTime);
    EXPECT_EQ(s.goal.settleTime, goal.goal.settleTime);
    EXPECT_EQ(s.weights.settle, goal.weights.settle);
    EXPECT_EQ(0,
        std::memcmp(&s.weights, &goal.weights, sizeof(CostWeights)));
    Workspace workspace;
    RolloutInput const input = { &model.model,
        &model.terrain,
        record.start,
        &record.spline,
        record.steps,
        record.dt,
        &goal.goal,
        &goal.weights,
        nullptr };
    RolloutResult const result = rollout(input, workspace);
    EXPECT_EQ(record.stepsRun, result.stepsRun);
    EXPECT_EQ(0, std::memcmp(&record.end, &result.end, sizeof(State)));
    EXPECT_EQ(0,
        std::memcmp(&record.cost.total, &result.cost.total, sizeof(double)));
}

TEST(SynthanimSampler, shiftedBestResamplesThePreviousBest)
{
    SmallSearch s;
    ControlSpline previous{};
    previous.t0 = 0.0;
    previous.spacing = 0.1;
    previous.knotCount = 4;
    for (int i = 0; i < 4; ++i)
        previous.knots[i].target[0] = 1.0 + i * i;
    SamplerConfig config;
    config.knotSpacing = 0.1;
    config.horizonKnots = 4;
    double const rest = restControls(s.model).target[0];

    ProposalContext const partial = { &s.model,
        &s.start,
        &s.goal,
        &config,
        0.05,
        &previous };
    ControlSpline const resampled = shiftedBestProposal(partial);
    EXPECT_EQ(0.05, resampled.t0);
    for (int i = 0; i < 3; ++i)
    {
        double const t = 0.05 + 0.1 * i;
        EXPECT_NEAR(evaluate(previous, t).target[0],
            resampled.knots[i].target[0],
            1e-12)
            << i;
    }
    EXPECT_EQ(rest, resampled.knots[3].target[0]);

    ProposalContext const whole = { &s.model,
        &s.start,
        &s.goal,
        &config,
        0.1,
        &previous };
    ControlSpline const shifted = shiftedBestProposal(whole);
    for (int i = 0; i < 3; ++i)
        EXPECT_EQ(previous.knots[i + 1].target[0], shifted.knots[i].target[0]);
    EXPECT_EQ(rest, shifted.knots[3].target[0]);
}

TEST(SynthanimSearch, stopsWhenTheCommittedMotionFalls)
{
    SmallSearch s;
    State lying = s.start;
    lying.q[1] = -0.01;
    lying.q[2] = 1.5707963267948966;

    RolloutPool pool(1);
    Search search(s.model,
        s.terrain,
        s.goal,
        s.weights,
        s.config,
        shiftedBestProposal,
        pool,
        nullptr);
    search.run(lying,
        0.05,
        [](IterationReport const&)
        {
        });

    std::vector<State> const& committed = search.committed();
    ASSERT_GE(committed.size(), 2u);
    EXPECT_LT(committed.size(), 51u);
    EXPECT_TRUE(hasFallen(s.model, s.terrain, committed.back()));
}

TEST(SynthanimSearch, committedCostChargesAFallToTheEnd)
{
    SmallSearch s;
    State lying = s.start;
    lying.q[1] = -0.01;
    lying.q[2] = 1.5707963267948966;

    RolloutPool pool(1);
    auto run = [&](State const& start, std::size_t& stepsCommitted)
    {
        Search search(s.model,
            s.terrain,
            s.goal,
            s.weights,
            s.config,
            shiftedBestProposal,
            pool,
            nullptr);
        search.run(start,
            0.05,
            [](IterationReport const&)
            {
            });
        stepsCommitted = search.committed().size() - 1;
        return search.committedCost();
    };

    std::size_t fellAfter = 0;
    CostTerms const fell = run(lying, fellAfter);
    std::size_t completed = 0;
    CostTerms const stood = run(s.start, completed);
    ASSERT_LT(fellAfter, 50u);
    EXPECT_EQ(50u, completed);

    double const expected = s.weights.fall * double(50 - fellAfter) * 0.001;
    EXPECT_NEAR(expected, fell.value[std::size_t(Term::Fall)], 1e-9);
    EXPECT_EQ(0.0, stood.value[std::size_t(Term::Fall)]);
    EXPECT_GT(fell.total, stood.total);
}

TEST(SynthanimLog, isByteIdenticalAcrossRuns)
{
    SmallSearch s;
    std::string const first = testing::TempDir() + "synthanim_log_a.bin";
    std::string const second = testing::TempDir() + "synthanim_log_b.bin";
    std::string const a = s.runLogged(first);
    std::string const b = s.runLogged(second);
    std::remove(first.c_str());
    std::remove(second.c_str());
    ASSERT_FALSE(a.empty());
    EXPECT_TRUE(a == b);
}

TEST(SynthanimLog, paddingDoesNotReachTheFile)
{
    SmallSearch s;
    auto write = [&](unsigned char poison, std::string const& path)
    {
        Model model = s.model;
        Terrain terrain = s.terrain;
        auto* modelBytes = reinterpret_cast<unsigned char*>(&model);
        std::size_t const rootEnd = sizeof(model.root);
        std::memset(modelBytes + rootEnd,
            poison,
            offsetof(Model, pinPoint) - rootEnd);
        auto* terrainBytes = reinterpret_cast<unsigned char*>(&terrain);
        std::size_t const countEnd =
            offsetof(Terrain, boxCount) + sizeof(terrain.boxCount);
        std::memset(terrainBytes + countEnd,
            poison,
            offsetof(Terrain, boxes) - countEnd);
        {
            RolloutLog log(path);
            log.writeModel(model, terrain);
        }
        std::string bytes = SmallSearch::readFile(path);
        std::remove(path.c_str());
        return bytes;
    };

    std::string const a = write(0x00, testing::TempDir() + "synthanim_p0.bin");
    std::string const b = write(0xa5, testing::TempDir() + "synthanim_p1.bin");
    ASSERT_FALSE(a.empty());
    EXPECT_TRUE(a == b);
}

TEST(SynthanimLog, headerRecordsTheLayout)
{
    SmallSearch s;
    std::string const path = testing::TempDir() + "synthanim_header.bin";
    {
        RolloutLog log(path);
        log.writeModel(s.model, s.terrain);
    }
    std::string const bytes = SmallSearch::readFile(path);
    RolloutLogContents contents;
    ASSERT_TRUE(readRolloutLog(path, contents));
    std::remove(path.c_str());

    RolloutLogHeader const& header = contents.header;
    EXPECT_EQ(10u, header.version);
    EXPECT_EQ(0x01020304u, header.byteOrder);
    EXPECT_EQ(uint32_t(kMaxBodies), header.maxBodies);
    EXPECT_EQ(uint32_t(kMaxJoints), header.maxJoints);
    EXPECT_EQ(uint32_t(kMaxDof), header.maxDof);
    EXPECT_EQ(uint32_t(kMaxContacts), header.maxContacts);
    EXPECT_EQ(uint32_t(kMaxProbes), header.maxProbes);
    EXPECT_EQ(uint32_t(kMaxKnots), header.maxKnots);
    EXPECT_EQ(uint32_t(kMaxBoxes), header.maxBoxes);
    EXPECT_EQ(uint32_t(kTermCount), header.termCount);
    EXPECT_LE(header.modelRecordSize, sizeof(ModelRecord));
    EXPECT_LE(header.goalRecordSize, sizeof(GoalRecord));
    EXPECT_LE(header.rolloutRecordSize, sizeof(RolloutRecord));

    std::size_t const headerBytes = 4 + 13 * sizeof(uint32_t);
    ASSERT_GE(bytes.size(), headerBytes + 2 * sizeof(uint32_t));
    uint32_t tagAndSize[2];
    std::memcpy(tagAndSize, bytes.data() + headerBytes, sizeof(tagAndSize));
    EXPECT_EQ(header.modelRecordSize, tagAndSize[1]);
    std::size_t const recordEnd =
        headerBytes + 2 * sizeof(uint32_t) + tagAndSize[1];
    EXPECT_EQ(recordEnd, bytes.size());
    ASSERT_EQ(1u, contents.models.size());
    EXPECT_EQ(0,
        std::memcmp(&s.model.bones,
            &contents.models[0].model.bones,
            sizeof(s.model.bones)));
}

TEST(SynthanimLog, rejectsAnotherVersion)
{
    SmallSearch s;
    std::string const path = testing::TempDir() + "synthanim_version.bin";
    {
        RolloutLog log(path);
        log.writeModel(s.model, s.terrain);
    }
    std::string bytes = SmallSearch::readFile(path);
    ASSERT_GE(bytes.size(), 4 + sizeof(uint32_t));
    uint32_t const oldVersion = 3;
    std::memcpy(bytes.data() + 4, &oldVersion, sizeof(oldVersion));
    {
        std::ofstream out(path, std::ios::binary);
        out.write(bytes.data(), std::streamsize(bytes.size()));
    }

    RolloutLogContents contents;
    EXPECT_FALSE(readRolloutLog(path, contents));
    std::remove(path.c_str());
    EXPECT_EQ(3u, contents.header.version);
    EXPECT_TRUE(contents.models.empty());
}
