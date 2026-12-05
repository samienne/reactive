#include "testmodels.h"

#include <gtest/gtest.h>
#include <synthanim/conditions.h>
#include <synthanim/rollout.h>
#include <synthanim/rolloutlog.h>
#include <synthanim/sampler.h>
#include <synthanim/search.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace synthanim;

namespace
{
    struct NoisySearch
    {
        Model model = makeHumanBiped();
        Terrain terrain = flatTerrain();
        State start = test::settledState(model, terrain, 0.2);
        Goal goal = {
            centerOfMass(model, restState(model, terrain)).y, -1, 0.0, 0.0
        };
        CostWeights weights;
        SamplerConfig config = makeConfig();

        static SamplerConfig makeConfig()
        {
            SamplerConfig config;
            config.samples = 8;
            config.iterations = 2;
            config.horizonKnots = 4;
            config.seed = 5;
            return config;
        }

        std::vector<State> run(int threads,
            Conditions const* conditions,
            RolloutLog* log = nullptr) const
        {
            RolloutPool pool(threads);
            Search search(model,
                terrain,
                goal,
                weights,
                config,
                shiftedBestProposal,
                pool,
                log);
            if (conditions)
            {
                search.setConditions(*conditions);
            }
            search.run(start,
                0.2,
                [](IterationReport const&)
                {
                });
            return search.committed();
        }
    };

    bool sameStates(std::vector<State> const& a, std::vector<State> const& b)
    {
        return a.size() == b.size()
            && std::memcmp(a.data(), b.data(), a.size() * sizeof(State)) == 0;
    }
} // namespace

TEST(SynthanimConditions, motorNoiseIsSeededAndSmooth)
{
    MotorNoise noise;
    noise.scale = 0.1;
    MotorNoiseState a = startMotorNoise(7);
    MotorNoiseState b = startMotorNoise(7);
    a.torque.fill(100.0);
    b.torque.fill(100.0);
    double previous = 0.0;
    double largestJump = 0.0;
    for (int i = 0; i < 200; ++i)
    {
        JointTorques const x = nextMotorNoise(noise, a, 4, 0.001);
        JointTorques const y = nextMotorNoise(noise, b, 4, 0.001);
        EXPECT_EQ(0, std::memcmp(&x, &y, sizeof(JointTorques)));
        largestJump = std::max(largestJump, std::abs(x[0] - previous));
        previous = x[0];
        EXPECT_EQ(0.0, x[4]);
    }
    EXPECT_NE(0.0, previous);
    EXPECT_LT(largestJump, 0.1 * 105.0);
}

TEST(SynthanimConditions, zeroNoiseAndOneRobustSampleChangeNothing)
{
    NoisySearch s;
    Conditions conditions;
    conditions.reactionDelay = -1.0;
    conditions.robustSamples = 1;
    conditions.robustMode = RobustMode::Worst;
    EXPECT_TRUE(sameStates(s.run(2, nullptr), s.run(2, &conditions)));
}

TEST(SynthanimConditions, noisyRunsDoNotDependOnThreadCount)
{
    NoisySearch s;
    Conditions conditions;
    conditions.motorNoise.scale = 0.1;
    conditions.robustSamples = 2;
    std::vector<State> const one = s.run(1, &conditions);
    EXPECT_TRUE(sameStates(one, s.run(3, &conditions)));
    EXPECT_FALSE(sameStates(one, s.run(1, nullptr)));
    ASSERT_EQ(201u, one.size());
}

TEST(SynthanimConditions, noiseSeedSelectsTheCommittedNoise)
{
    NoisySearch s;
    Conditions conditions;
    conditions.motorNoise.scale = 0.1;
    std::vector<State> const first = s.run(2, &conditions);
    conditions.noiseSeed = 2;
    EXPECT_FALSE(sameStates(first, s.run(2, &conditions)));
}

TEST(SynthanimConditions, plannerLearnsOfThePushAfterTheDelay)
{
    NoisySearch s;
    Conditions conditions;
    conditions.hasPush = true;
    conditions.push = { 0, { 30.0, 0.0 }, s.start.time + 0.03, 0.2 };
    conditions.reactionDelay = 0.1;
    conditions.noiseSeed = 7;
    double const reveal = s.start.time + 0.13;
    std::string const path = testing::TempDir() + "synthanim_delay.bin";
    std::vector<State> committed;
    {
        RolloutLog log(path);
        committed = s.run(2, &conditions, &log);
    }
    RolloutLogContents contents;
    ASSERT_TRUE(readRolloutLog(path, contents));
    std::remove(path.c_str());
    ASSERT_EQ(1u, contents.goals.size());
    Conditions const& logged = contents.goals[0].conditions;
    EXPECT_TRUE(logged.hasPush);
    EXPECT_EQ(conditions.reactionDelay, logged.reactionDelay);
    EXPECT_EQ(conditions.push.force.x, logged.push.force.x);
    EXPECT_EQ(conditions.noiseSeed, logged.noiseSeed);
    EXPECT_FALSE(sameStates(committed, s.run(2, nullptr)));

    bool startsAtReveal = false;
    int before = 0;
    int after = 0;
    Workspace workspace;
    for (RolloutRecord const& record : contents.rollouts)
    {
        double const t = record.start.time;
        bool const known = t >= reveal - 0.0005;
        startsAtReveal = startsAtReveal || std::abs(t - reveal) < 0.0005;
        (known ? after : before) += 1;
        RolloutInput const input = { &s.model,
            &s.terrain,
            record.start,
            &record.spline,
            record.steps,
            record.dt,
            &s.goal,
            &s.weights,
            known ? &conditions.push : nullptr };
        RolloutResult const result = rollout(input, workspace);
        EXPECT_EQ(0, std::memcmp(&record.end, &result.end, sizeof(State)))
            << "window starting at " << t;
    }
    EXPECT_TRUE(startsAtReveal);
    EXPECT_GT(before, 0);
    EXPECT_GT(after, 0);
}
