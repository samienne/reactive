#pragma once

#include "model.h"
#include "terrain.h"

namespace synthanim
{
    /**
     * @brief Simulation state.
     *
     * Time in seconds, generalised positions q and velocities v, laid out
     * as described on Model. Entries past dofCount are unused.
     */
    struct State
    {
        double time;
        std::array<double, kMaxDof> q;
        std::array<double, kMaxDof> v;
    };

    /**
     * @brief PD target angle per joint, in radians.
     */
    struct Controls
    {
        std::array<double, kMaxJoints> target;
    };

    /**
     * @brief Every joint targets its rest angle.
     */
    Controls restControls(Model const& model);

    /**
     * @brief The rest pose with zero velocity, standing on the terrain.
     *
     * Shifted vertically so that the lowest contact point touches the
     * terrain with zero depth. A pinned model is not shifted.
     */
    State restState(Model const& model, Terrain const& terrain);
} // namespace synthanim
