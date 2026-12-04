#include "testmodels.h"

#include <synthanim/dynamics.h>

#include <algorithm>
#include <cmath>

namespace synthanim::test
{
    Model makeRodChain(int bodies, double length, double mass)
    {
        Model model{};
        model.root = RootType::Pinned;
        model.bodyCount = bodies;
        model.jointCount = bodies - 1;
        for (int b = 0; b < bodies; ++b)
        {
            Bone& bone = model.bones[b];
            bone.length = length;
            bone.axis = { 0.0, -1.0 };
            bone.mass = mass;
            bone.comFraction = 0.5;
            bone.inertia = mass * length * length / 12.0;
        }
        for (int j = 0; j < model.jointCount; ++j)
        {
            Joint& joint = model.joints[j];
            joint.parent = j;
            joint.attach = { 0.0, -length };
            joint.minAngle = -1.0e9;
            joint.maxAngle = 1.0e9;
            joint.strength = 1.0e9;
        }
        model.head = { 0, { 0.0, 0.0 } };
        model.gravity = 9.81;
        return model;
    }

    bool probesBelowGround(Model const& model,
        Terrain const& terrain,
        State const& state)
    {
        Kinematics const kin = computeKinematics(model, state);
        for (int p = 0; p < model.probeCount; ++p)
        {
            Vec2 const pos = pointPosition(kin, model.fallProbes[p]);
            if (queryTerrain(terrain, pos).depth > 0.0)
                return true;
        }
        return false;
    }

    double maxEnergyError(Model const& model, double dt, double seconds)
    {
        Terrain const terrain = flatTerrain(-1.0e9);
        State state{};
        state.q[0] = 1.0;
        double const e0 =
            kineticEnergy(model, state) + potentialEnergy(model, state);
        double error = 0.0;
        int const steps = int(seconds / dt + 0.5);
        for (int i = 0; i < steps; ++i)
        {
            state = step(model, terrain, state, Controls{}, dt);
            double const e =
                kineticEnergy(model, state) + potentialEnergy(model, state);
            error = std::max(error, std::abs(e - e0));
        }
        return error;
    }

    State settledState(Model const& model,
        Terrain const& terrain,
        double seconds,
        double dt)
    {
        State state = restState(model, terrain);
        Controls const controls = restControls(model);
        int const steps = int(seconds / dt + 0.5);
        for (int i = 0; i < steps; ++i)
            state = step(model, terrain, state, controls, dt);
        return state;
    }
} // namespace synthanim::test
