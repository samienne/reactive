#include "testmodels.h"

#include <gtest/gtest.h>
#include <synthanim/cost.h>
#include <synthanim/stability.h>

#include <cmath>
#include <vector>

using namespace synthanim;

namespace
{
    Support const kSupport{ false, -0.05, 0.15, 0.0 };

    std::vector<State> standStill(Model const& model,
        Terrain const& terrain,
        State state,
        double seconds,
        std::vector<Controls>* controls)
    {
        double const dt = 0.001;
        Controls const rest = restControls(model);
        std::vector<State> states{ state };
        for (int i = 0; i < int(std::lround(seconds / dt)); ++i)
        {
            state = step(model, terrain, state, rest, dt);
            states.push_back(state);
            controls->push_back(rest);
        }
        return states;
    }
} // namespace

TEST(StabilityTest, StillCentredBodyHasHalfTheSupport)
{
    double const xcom =
        extrapolatedCom({ 0.05, 1.0 }, { 0.0, 0.0 }, 9.81, 0.0);
    EXPECT_DOUBLE_EQ(0.05, xcom);
    EXPECT_NEAR(0.1, stabilityMargin(xcom, kSupport), 1e-12);
}

TEST(StabilityTest, MovingBodyExtrapolatesByVelocityOverW0)
{
    double const height = 0.9;
    double const w0 = std::sqrt(9.81 / height);
    double const xcom =
        extrapolatedCom({ 0.05, 1.0 }, { 0.2, 0.0 }, 9.81, 0.1);
    EXPECT_NEAR(0.05 + 0.2 / w0, xcom, 1e-12);
    EXPECT_NEAR(0.15 - xcom, stabilityMargin(xcom, kSupport), 1e-12);
}

TEST(StabilityTest, OutsideSupportIsNegative)
{
    double const xcom =
        extrapolatedCom({ 0.1, 1.0 }, { 1.0, 0.0 }, 9.81, 0.0);
    EXPECT_LT(stabilityMargin(xcom, kSupport), 0.0);
    EXPECT_NEAR(-0.07, stabilityMargin(-0.12, kSupport), 1e-12);
}

TEST(StabilityTest, StandingBipedIsSupportedAndRecovered)
{
    Model const model = makeHumanBiped();
    Terrain const terrain = flatTerrain();
    std::vector<Controls> controls;
    std::vector<State> const states = standStill(model,
        terrain,
        test::settledState(model, terrain, 0.5),
        0.5,
        &controls);

    double const margin = minStabilityMargin(model, terrain, states, 0.0);
    EXPECT_GT(margin, 0.0);
    EXPECT_LT(margin, 0.2);
    EXPECT_TRUE(hasRecovered(model, terrain, states));

    std::vector<State> moving = states;
    moving.back().v[0] = 0.5;
    EXPECT_FALSE(hasRecovered(model, terrain, moving));
}

TEST(StabilityTest, BumpTestWithoutForceDoesNotDeviate)
{
    Model const model = makeHumanBiped();
    Terrain const terrain = flatTerrain();
    std::vector<Controls> controls;
    std::vector<State> const states = standStill(model,
        terrain,
        test::settledState(model, terrain, 0.5),
        1.0,
        &controls);

    double const t = states.front().time + 0.2;
    Push const none{ 0, { 0.0, 0.0 }, t, 0.1 };
    BumpResult const still =
        bumpTest(model, terrain, states, controls, none, 0.5);
    EXPECT_FALSE(still.fell);
    EXPECT_EQ(0.0, still.peak);

    Push const bump{ 0, { 50.0, 0.0 }, t, 0.1 };
    BumpResult const bumped =
        bumpTest(model, terrain, states, controls, bump, 0.5);
    EXPECT_GT(bumped.initial, 0.0);
    EXPECT_GE(bumped.peak, bumped.initial);
}

TEST(StabilityTest, MarginTermIsFreeWhenOff)
{
    Model const model = makeHumanBiped();
    Terrain const terrain = flatTerrain();
    State const state = test::settledState(model, terrain, 0.5);
    Goal const goal{ 1.0, -1, 0.0, 0.0 };
    CostWeights weights;
    StepInfo info;
    step(model, terrain, state, restControls(model), 0.001, &info);
    CostAccumulator off(model, terrain, goal, weights);
    off.addStep(state, info, 0.001);
    weights.stabilityMargin = 1.0;
    weights.contactMargin = 1.0;
    CostAccumulator on(model, terrain, goal, weights);
    on.addStep(state, info, 0.001);
    EXPECT_EQ(0.0, off.terms().value[std::size_t(Term::StabilityMargin)]);
    EXPECT_EQ(0.0, off.terms().value[std::size_t(Term::ContactMargin)]);
    EXPECT_GE(on.terms().value[std::size_t(Term::StabilityMargin)], 0.0);
    EXPECT_GE(on.terms().value[std::size_t(Term::ContactMargin)], 0.0);
}
