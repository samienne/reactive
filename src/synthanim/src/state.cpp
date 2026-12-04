#include <synthanim/dynamics.h>
#include <synthanim/state.h>

#include <algorithm>
#include <limits>

namespace synthanim
{
    Controls restControls(Model const& model)
    {
        Controls controls{};
        for (int j = 0; j < model.jointCount; ++j)
            controls.target[j] = model.joints[j].restAngle;
        return controls;
    }

    State restState(Model const& model, Terrain const& terrain)
    {
        State state{};
        int const rootDofs = rootDofCount(model);
        for (int j = 0; j < model.jointCount; ++j)
            state.q[rootDofs + j] = model.joints[j].restAngle;

        if (model.root == RootType::Pinned || model.contactCount == 0)
            return state;

        Kinematics const kin = computeKinematics(model, state);
        double deepest = -std::numeric_limits<double>::infinity();
        for (int c = 0; c < model.contactCount; ++c)
        {
            Vec2 const p = pointPosition(kin, model.contacts[c]);
            deepest = std::max(deepest, queryTerrain(terrain, p).depth);
        }
        state.q[1] += deepest;
        return state;
    }
} // namespace synthanim
