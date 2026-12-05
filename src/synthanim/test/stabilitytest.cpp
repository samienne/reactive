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
    double const kDt = 0.001;

    std::vector<State> standStill(Model const& model,
        Terrain const& terrain,
        State state,
        double seconds,
        std::vector<Controls>* controls)
    {
        Controls const rest = restControls(model);
        std::vector<State> states{ state };
        for (int i = 0; i < int(std::lround(seconds / kDt)); ++i)
        {
            state = step(model, terrain, state, rest, kDt);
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

TEST(StabilityTest, ContactSlidingEarlyInTheWindowHasNotRecovered)
{
    Model const model = makeHumanBiped();
    Terrain const terrain = flatTerrain();
    std::vector<Controls> controls;
    std::vector<State> states = standStill(model,
        terrain,
        test::settledState(model, terrain, 0.5),
        0.5,
        &controls);
    ASSERT_TRUE(hasRecovered(model, terrain, states));

    states[states.size() / 2].v[0] = 0.2;
    EXPECT_FALSE(hasRecovered(model, terrain, states));
}

TEST(StabilityTest, CreepingBodyHasNotRecovered)
{
    Model const model = makeHumanBiped();
    Terrain const terrain = flatTerrain();
    std::vector<Controls> controls;
    std::vector<State> const still = standStill(model,
        terrain,
        test::settledState(model, terrain, 0.5),
        0.5,
        &controls);
    double const t0 = still.front().time;
    double const span = still.back().time - t0;
    double const drift = centerOfMass(model, still.back()).x
        - centerOfMass(model, still.front()).x;
    auto creep = [&](double travel)
    {
        std::vector<State> states = still;
        for (State& state : states)
        {
            state.q[0] += (travel - drift) * (state.time - t0) / span;
        }
        return states;
    };

    EXPECT_FALSE(hasRecovered(model, terrain, creep(0.0185)));
    EXPECT_TRUE(hasRecovered(model, terrain, creep(0.005)));
}

TEST(StabilityTest, AirborneToeTipMayMove)
{
    Model const model = makeHumanBiped();
    Terrain const terrain = flatTerrain();
    std::vector<Controls> controls;
    std::vector<State> states = standStill(model,
        terrain,
        test::settledState(model, terrain, 0.5),
        0.5,
        &controls);
    std::size_t const toe = std::size_t(rootDofCount(model) + kMtpL);
    for (State& state : states)
    {
        state.q[toe] += 0.3;
    }
    states.back().v[toe] = 2.0;
    Kinematics const kin = computeKinematics(model, states.back());
    Vec2 const tip = pointPosition(kin,
        model.contacts[footContact(0, kToeTipContact)]);
    ASSERT_LT(queryTerrain(terrain, tip).depth, 0.0);

    EXPECT_TRUE(hasRecovered(model, terrain, states));
}

TEST(StabilityTest, HistoryShorterThanTheWindowHasNotRecovered)
{
    Model const model = makeHumanBiped();
    Terrain const terrain = flatTerrain();
    std::vector<Controls> controls;
    std::vector<State> const states = standStill(model,
        terrain,
        test::settledState(model, terrain, 0.5),
        0.4,
        &controls);

    EXPECT_FALSE(hasRecovered(model, terrain, states));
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
        bumpTest(model, terrain, states, controls, kDt, none, 0.5);
    EXPECT_FALSE(still.fell);
    EXPECT_EQ(0.0, still.peak);

    Push const bump{ 0, { 50.0, 0.0 }, t, 0.1 };
    BumpResult const bumped =
        bumpTest(model, terrain, states, controls, kDt, bump, 0.5);
    EXPECT_GT(bumped.initial, 0.0);
    EXPECT_GE(bumped.peak, bumped.initial);
}

TEST(StabilityTest, BumpTestReplaysTheRunsPushAndNoise)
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
    Conditions conditions;
    conditions.hasPush = true;
    conditions.push = { 0, { 50.0, 0.0 }, t, 0.1 };
    conditions.motorNoise.scale = 0.1;
    BumpResult const still =
        bumpTest(model,
            terrain,
            states,
            controls,
            kDt,
            none,
            0.5,
            conditions);
    EXPECT_EQ(0.0, still.peak);

    Push const bump{ 0, { -50.0, 0.0 }, t, 0.1 };
    BumpResult const bumped =
        bumpTest(model,
            terrain,
            states,
            controls,
            kDt,
            bump,
            0.5,
            conditions);
    EXPECT_GT(bumped.initial, 0.0);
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

TEST(StabilityTest, HeelOffSupportRunsFromBallToToeTip)
{
    Model const model = makeHumanBiped();
    Terrain const terrain = flatTerrain();
    State state = restState(model, terrain);
    int const rootDofs = rootDofCount(model);
    double const lift = 0.4;
    for (int side = 0; side < 2; ++side)
    {
        state.q[rootDofs + (side == 0 ? kAnkleL : kAnkleR)] -= lift;
        state.q[rootDofs + (side == 0 ? kMtpL : kMtpR)] = lift;
    }
    Kinematics const kin = computeKinematics(model, state);
    auto const at = [&](FootContact point)
    {
        return pointPosition(kin, model.contacts[footContact(0, point)]);
    };
    Vec2 const heel = at(kHeelContact);
    Vec2 const ball = at(kBallContact);
    Vec2 const tip = at(kToeTipContact);
    ASSERT_GT(heel.y, ball.y + 0.05);
    ASSERT_NEAR(ball.y, tip.y, 1e-9);

    state.q[1] -= ball.y;
    Support const support =
        supportOf(model, terrain, computeKinematics(model, state), 1e-6);
    ASSERT_FALSE(support.empty);
    EXPECT_NEAR(ball.x, support.lo, 1e-9);
    EXPECT_NEAR(tip.x, support.hi, 1e-9);
}
