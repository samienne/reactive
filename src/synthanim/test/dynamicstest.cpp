#include "testmodels.h"

#include <Eigen/Eigenvalues>
#include <gtest/gtest.h>
#include <synthanim/dynamics.h>
#include <synthanim/random.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

using namespace synthanim;

namespace
{
    double const kPi = 3.14159265358979323846;

    State randomState(Model const& model, Rng& rng)
    {
        State state{};
        int const n = dofCount(model);
        for (int k = 0; k < n; ++k)
        {
            state.q[k] = 2.0 * rng.uniform() - 1.0;
            state.v[k] = 4.0 * rng.uniform() - 2.0;
        }
        return state;
    }

    State displaced(Model const& model, State state, double h)
    {
        int const n = dofCount(model);
        for (int k = 0; k < n; ++k)
            state.q[k] += h * state.v[k];
        return state;
    }

    std::vector<BodyPoint> testPoints(Model const& model)
    {
        std::vector<BodyPoint> points;
        for (int b = 0; b < model.bodyCount; ++b)
            points.push_back({ b, { 0.13, -0.27 } });
        for (int c = 0; c < model.contactCount; ++c)
            points.push_back(model.contacts[c]);
        return points;
    }

    Controls swingingControls(Model const& model, double t)
    {
        Controls controls = restControls(model);
        for (int j = 0; j < model.jointCount; ++j)
            controls.target[j] += 0.4 * std::sin(2.0 * kPi * (1.0 + j) * t);
        return controls;
    }
} // namespace

TEST(SynthanimDynamics, pointVelocityMatchesFiniteDifference)
{
    Model const model = makeHumanBiped();
    Rng rng{ 42 };
    double const h = 1e-7;
    for (int trial = 0; trial < 20; ++trial)
    {
        State const state = randomState(model, rng);
        for (BodyPoint const point : testPoints(model))
        {
            Vec2 const plus =
                pointPosition(model, displaced(model, state, h), point);
            Vec2 const minus =
                pointPosition(model, displaced(model, state, -h), point);
            Vec2 const velocity = pointVelocity(model, state, point);
            EXPECT_NEAR((plus.x - minus.x) / (2.0 * h), velocity.x, 1e-6);
            EXPECT_NEAR((plus.y - minus.y) / (2.0 * h), velocity.y, 1e-6);
        }
    }
}

TEST(SynthanimDynamics, biasAccelerationMatchesFiniteDifference)
{
    Model const model = makeHumanBiped();
    Rng rng{ 7 };
    double const h = 1e-6;
    for (int trial = 0; trial < 20; ++trial)
    {
        State const state = randomState(model, rng);
        for (BodyPoint const point : testPoints(model))
        {
            Vec2 const plus =
                pointVelocity(model, displaced(model, state, h), point);
            Vec2 const minus =
                pointVelocity(model, displaced(model, state, -h), point);
            Vec2 const bias =
                pointBiasAcceleration(computeKinematics(model, state), point);
            EXPECT_NEAR((plus.x - minus.x) / (2.0 * h), bias.x, 1e-6);
            EXPECT_NEAR((plus.y - minus.y) / (2.0 * h), bias.y, 1e-6);
        }
    }
}

TEST(SynthanimDynamics, massMatrixIsSymmetricPositiveDefinite)
{
    Model const model = makeHumanBiped();
    Rng rng{ 3 };
    for (int trial = 0; trial < 20; ++trial)
    {
        State const state = randomState(model, rng);
        DofMatrix const mass = massMatrix(model, state);
        int const n = dofCount(model);

        EXPECT_LT((mass - mass.transpose()).cwiseAbs().maxCoeff(), 1e-12);
        Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd> eigen(mass);
        EXPECT_GT(eigen.eigenvalues().minCoeff(), 0.0);

        Eigen::VectorXd const v =
            Eigen::Map<Eigen::VectorXd const>(state.v.data(), n);
        double const quadratic = 0.5 * v.dot(mass * v);
        double const energy = kineticEnergy(model, state);
        EXPECT_NEAR(energy, quadratic, 1e-10 * energy);
    }
}

TEST(SynthanimDynamics, pendulumPeriod)
{
    Model const model = test::makeRodChain(1, 1.0, 1.0);
    Terrain const terrain = flatTerrain(-1.0e9);
    Controls const controls{};
    double const dt = 1e-4;

    State state{};
    state.q[0] = 0.05;
    std::vector<double> crossings;
    for (int i = 0; i < 200000 && crossings.size() < 7; ++i)
    {
        State const next = step(model, terrain, state, controls, dt);
        if (state.q[0] > 0.0 && next.q[0] <= 0.0)
        {
            double const f = state.q[0] / (state.q[0] - next.q[0]);
            crossings.push_back(state.time + f * dt);
        }
        state = next;
    }
    ASSERT_EQ(7u, crossings.size());

    double const period = (crossings.back() - crossings.front()) / 6.0;
    double const c = 0.5;
    double const inertia = 1.0 / 12.0;
    double const expected =
        2.0 * kPi * std::sqrt((inertia + c * c) / (model.gravity * c));
    EXPECT_NEAR(expected, period, 0.002 * expected);
}

TEST(SynthanimDynamics, chainEnergyErrorIsFirstOrderInDt)
{
    Model const model = test::makeRodChain(3, 1.0, 1.0);
    double const scale = 1.0 * model.gravity * 1.0;

    // The integrator is not symplectic for a configuration-dependent mass
    // matrix, so energy drifts by O(dt); a missing force term would not
    // shrink with dt.
    double const coarse = test::maxEnergyError(model, 0.001, 10.0) / scale;
    double const fine = test::maxEnergyError(model, 0.0001, 10.0) / scale;
    RecordProperty("coarse", std::to_string(coarse));
    RecordProperty("fine", std::to_string(fine));
    EXPECT_LT(coarse, 0.1);
    EXPECT_LT(fine, 1e-2);
    EXPECT_GT(fine / coarse, 0.05);
    EXPECT_LT(fine / coarse, 0.15);
}

TEST(SynthanimDynamics, freeFallMatchesDiscreteSolution)
{
    Model const model = makeHumanBiped();
    State state = restState(model, flatTerrain());
    Terrain const terrain = flatTerrain(-1.0e9);
    Controls const controls = restControls(model);
    double const dt = 0.001;
    double const y0 = centerOfMass(model, state).y;

    for (int n = 1; n <= 1000; ++n)
    {
        state = step(model, terrain, state, controls, dt);
        double const expected = y0 - model.gravity * dt * dt * n * (n + 1) / 2;
        ASSERT_NEAR(expected, centerOfMass(model, state).y, 1e-9) << n;
    }
}

TEST(SynthanimDynamics, linearMomentumErrorIsFirstOrderInDt)
{
    Model model = makeHumanBiped();
    model.gravity = 0.0;

    auto maxDeviation = [&](double dt)
    {
        Terrain const terrain = flatTerrain(-1.0e9);
        double const mass = totalMass(model);
        State state = restState(model, flatTerrain());
        state.v[0] = 1.0;
        state.v[1] = 0.5;
        Vec2 const p0 = mass * comVelocity(model, state);
        double const p0Norm = std::sqrt(dot(p0, p0));

        double deviation = 0.0;
        int const steps = int(2.0 / dt + 0.5);
        for (int i = 0; i < steps; ++i)
        {
            Controls const controls = swingingControls(model, state.time);
            state = step(model, terrain, state, controls, dt);
            Vec2 const d = mass * comVelocity(model, state) - p0;
            deviation = std::max(deviation, std::sqrt(dot(d, d)) / p0Norm);
        }
        return deviation;
    };

    double const coarse = maxDeviation(0.001);
    double const fine = maxDeviation(0.0001);
    RecordProperty("coarse", std::to_string(coarse));
    RecordProperty("fine", std::to_string(fine));
    EXPECT_LT(coarse, 5e-3);
    EXPECT_LT(fine / coarse, 0.15);
}

TEST(SynthanimDynamics, pushForceOnlyInItsInterval)
{
    Push const push = { 0, { 300.0, -20.0 }, 0.5, 0.1 };
    EXPECT_EQ(0.0, pushForce(push, 0.499).x);
    EXPECT_EQ(300.0, pushForce(push, 0.5).x);
    EXPECT_EQ(-20.0, pushForce(push, 0.55).y);
    EXPECT_EQ(0.0, pushForce(push, 0.6).x);
    EXPECT_EQ(0.0, pushForce(push, 0.6).y);
}

TEST(SynthanimDynamics, pushAddsItsImpulseOnlyInItsWindow)
{
    Model model = makeHumanBiped();
    model.gravity = 0.0;
    Terrain const terrain = flatTerrain(-1.0e9);
    Controls const controls = restControls(model);
    double const dt = 0.001;
    double const mass = totalMass(model);
    Push const push = { 0, { 300.0, 0.0 }, 0.0505, 0.02 };

    State state = restState(model, flatTerrain());
    State unpushed = state;
    for (int i = 0; i < 100; ++i)
    {
        Vec2 const before = mass * comVelocity(model, state);
        bool const inWindow = pushForce(push, state.time).x != 0.0;
        state = step(model, terrain, state, controls, dt, nullptr, &push);
        unpushed = step(model, terrain, unpushed, controls, dt);
        Vec2 const change = mass * comVelocity(model, state) - before;
        if (inWindow)
        {
            EXPECT_NEAR(300.0 * dt, change.x, 0.01 * 300.0 * dt) << i;
        }
        else
        {
            EXPECT_NEAR(0.0, change.x, 1e-3 * 300.0 * dt) << i;
        }
        if (state.time < push.startTime)
        {
            ASSERT_EQ(0,
                std::memcmp(&state, &unpushed, sizeof(State)))
                << i;
        }
    }
    Vec2 const momentum = mass * comVelocity(model, state);
    EXPECT_NEAR(300.0 * 0.02, momentum.x, 0.01 * 300.0 * 0.02);
}

TEST(SynthanimDynamics, stepIsDeterministic)
{
    Model const model = makeHumanBiped();
    Terrain const terrain = flatTerrain();
    State const start = restState(model, terrain);

    auto run = [&]()
    {
        State state = start;
        for (int i = 0; i < 2000; ++i)
        {
            Controls const controls = swingingControls(model, state.time);
            state = step(model, terrain, state, controls, 0.001);
        }
        return state;
    };

    State const reference = run();
    State const again = run();
    EXPECT_EQ(0, std::memcmp(&reference, &again, sizeof(State)));

    std::vector<State> results(8);
    std::vector<std::thread> threads;
    for (State& result : results)
    {
        threads.emplace_back(
            [&]()
            {
                result = run();
            });
    }
    for (std::thread& thread : threads)
        thread.join();
    for (State const& result : results)
        EXPECT_EQ(0, std::memcmp(&reference, &result, sizeof(State)));
}

TEST(SynthanimDynamics, passiveStiffnessPullsToRestWithoutActuatorTorque)
{
    Model model = test::makeRodChain(2, 0.1, 0.2);
    model.gravity = 0.0;
    Joint& joint = model.joints[0];
    joint.strength = 0.0;
    joint.stiffness = 30.0;
    joint.damping = 0.5;
    Terrain const terrain = flatTerrain(-1.0e9);
    State state{};
    state.q[1] = 0.6;
    StepInfo info;
    for (int i = 0; i < 2000; ++i)
    {
        state = step(model, terrain, state, Controls{}, 1e-3, &info);
        ASSERT_EQ(0.0, info.actuatorTorque[0]);
    }
    EXPECT_NEAR(0.0, state.q[1], 1e-3);
}

TEST(SynthanimDynamics, passiveStiffnessBalancesTorqueUntilTheLimit)
{
    Model model = test::makeRodChain(2, 0.1, 0.2);
    model.gravity = 0.0;
    model.limits = { 10000.0, 20.0 };
    Joint& joint = model.joints[0];
    joint.strength = 0.0;
    joint.stiffness = 30.0;
    joint.damping = 0.5;
    joint.minAngle = -0.35;
    joint.maxAngle = 1.05;
    Terrain const terrain = flatTerrain(-1.0e9);

    auto const settle = [&](double torque)
    {
        State state{};
        JointTorques applied{};
        applied[0] = torque;
        for (int i = 0; i < 3000; ++i)
        {
            state = step(model,
                terrain,
                state,
                Controls{},
                1e-3,
                nullptr,
                nullptr,
                &applied);
        }
        return state.q[1];
    };
    EXPECT_NEAR(0.5, settle(15.0), 1e-3);
    double const atLimit = settle(60.0);
    EXPECT_GT(atLimit, joint.maxAngle);
    EXPECT_LT(atLimit, joint.maxAngle + 0.01);
}
