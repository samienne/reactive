#include "testmodels.h"

#include <gtest/gtest.h>
#include <synthanim/dynamics.h>
#include <synthanim/random.h>

#include <algorithm>
#include <cmath>
#include <string>

using namespace synthanim;

TEST(SynthanimContact, standsWithRestControls)
{
    Model const model = makeHumanBiped();
    Terrain const terrain = flatTerrain();
    Controls const controls = restControls(model);
    double const dt = 0.001;

    State state = restState(model, terrain);
    double settledX = 0.0;
    double settledY = 0.0;
    double maxDriftX = 0.0;
    double maxDriftY = 0.0;
    double maxPitch = 0.0;
    int saturatedSteps = 0;
    for (int i = 1; i <= 10000; ++i)
    {
        StepInfo info;
        state = step(model, terrain, state, controls, dt, &info);
        ASSERT_FALSE(test::probesBelowGround(model, terrain, state)) << i;
        if (i == 500)
        {
            settledX = state.q[0];
            settledY = state.q[1];
        }
        if (i > 500)
        {
            maxDriftX = std::max(maxDriftX, std::abs(state.q[0] - settledX));
            maxDriftY = std::max(maxDriftY, std::abs(state.q[1] - settledY));
        }
        maxPitch = std::max(maxPitch, std::abs(state.q[2]));
        if (i > 200)
        {
            for (int j = 0; j < model.jointCount; ++j)
                saturatedSteps += info.saturated[j] ? 1 : 0;
        }
    }
    RecordProperty("maxDriftX", std::to_string(maxDriftX));
    RecordProperty("maxDriftY", std::to_string(maxDriftY));
    RecordProperty("maxPitch", std::to_string(maxPitch));
    EXPECT_LT(maxDriftX, 0.01);
    EXPECT_LT(maxDriftY, 0.01);
    EXPECT_LT(maxPitch, 0.05);
    EXPECT_EQ(0, saturatedSteps);
}

TEST(SynthanimContact, restingContactSettles)
{
    Model const model = makeHumanBiped();
    Terrain const terrain = flatTerrain();
    Controls const controls = restControls(model);
    double const dt = 0.001;

    State state = restState(model, terrain);
    state.q[1] += 0.01;
    for (int i = 0; i < 1000; ++i)
        state = step(model, terrain, state, controls, dt);

    double maxSpeed = 0.0;
    double depthSum = 0.0;
    int depthCount = 0;
    for (int i = 0; i < 500; ++i)
    {
        state = step(model, terrain, state, controls, dt);
        Kinematics const kin = computeKinematics(model, state);
        for (int c = 0; c < model.contactCount; ++c)
        {
            BodyPoint const point = model.contacts[c];
            maxSpeed =
                std::max(maxSpeed, std::abs(pointVelocity(kin, point).y));
            depthSum += queryTerrain(terrain, pointPosition(kin, point)).depth;
            ++depthCount;
        }
    }
    double const meanDepth = depthSum / depthCount;
    double const expected =
        totalMass(model) * model.gravity
        / (model.contactCount * model.contact.kn);
    RecordProperty("maxSpeed", std::to_string(maxSpeed));
    RecordProperty("meanDepth", std::to_string(meanDepth));
    EXPECT_LT(maxSpeed, 1e-3);
    EXPECT_NEAR(expected, meanDepth, 0.2 * expected);
}

TEST(SynthanimContact, actuatorTorqueRespectsStrength)
{
    Model const model = makeHumanBiped();
    Terrain const terrain = flatTerrain();
    double const dt = 0.001;

    for (double offset : { 1.0, -1.0 })
    {
        Controls controls = restControls(model);
        for (int j = 0; j < model.jointCount; ++j)
            controls.target[j] += offset;

        State state = restState(model, terrain);
        int saturatedSteps = 0;
        for (int i = 0; i < 1000; ++i)
        {
            StepInfo info;
            state = step(model, terrain, state, controls, dt, &info);
            for (int j = 0; j < model.jointCount; ++j)
            {
                double const strength = model.joints[j].strength;
                ASSERT_LE(std::abs(info.actuatorTorque[j]), strength + 1e-9)
                    << "joint " << j << " step " << i;
                saturatedSteps += info.saturated[j] ? 1 : 0;
            }
        }
        EXPECT_GT(saturatedSteps, 0);
    }
}

TEST(SynthanimContact, kneeLimitHolds)
{
    Model const model = makeHumanBiped();
    Terrain const terrain = flatTerrain();
    Controls controls = restControls(model);
    controls.target[kKneeL] = 0.5;
    controls.target[kKneeR] = 0.5;

    State state = restState(model, terrain);
    double maxKnee = -1.0;
    for (int i = 0; i < 2000; ++i)
    {
        state = step(model, terrain, state, controls, 0.001);
        int const rootDofs = rootDofCount(model);
        maxKnee = std::max(maxKnee, state.q[rootDofs + kKneeL]);
        maxKnee = std::max(maxKnee, state.q[rootDofs + kKneeR]);
    }
    RecordProperty("maxKnee", std::to_string(maxKnee));
    EXPECT_LT(maxKnee, 0.05);
}

TEST(SynthanimContact, activeSetKeepsStrengthAndPushingContacts)
{
    Model const biped = makeHumanBiped();
    Terrain terrain = flatTerrain();
    terrain.boxCount = 1;
    terrain.boxes[0] = { { 0.1, -1.0 }, { 1.0, 0.02 } };
    State const rest = restState(biped, terrain);
    int const n = dofCount(biped);
    Rng rng{ 7 };

    int maxSolves = 0;
    for (int trial = 0; trial < 4000; ++trial)
    {
        Model model = biped;
        Controls controls = restControls(model);
        for (int j = 0; j < model.jointCount; ++j)
        {
            model.joints[j].strength *= 0.02 + rng.uniform();
            controls.target[j] += 1.5 * rng.normal();
        }
        State state = rest;
        state.q[1] -= 0.01 * rng.uniform();
        for (int k = 2; k < n; ++k)
            state.q[k] += 0.2 * rng.normal();
        for (int k = 0; k < n; ++k)
            state.v[k] = 2.0 * rng.normal();

        StepInfo info;
        step(model, terrain, state, controls, 0.001, &info);
        maxSolves = std::max(maxSolves, info.solveCount);
        for (int j = 0; j < model.jointCount; ++j)
        {
            double const strength = model.joints[j].strength;
            ASSERT_LE(std::abs(info.actuatorTorque[j]), strength + 1e-9)
                << "joint " << j << " trial " << trial;
        }
        for (int c = 0; c < model.contactCount; ++c)
        {
            if (info.contacts[c].active)
            {
                ASSERT_GE(info.contacts[c].normalForce, 0.0)
                    << "contact " << c << " trial " << trial;
            }
        }
    }
    RecordProperty("maxSolves", std::to_string(maxSolves));
    EXPECT_GT(maxSolves, 4);
}
