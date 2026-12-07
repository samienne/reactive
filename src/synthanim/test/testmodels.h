#pragma once

#include <synthanim/model.h>
#include <synthanim/state.h>
#include <synthanim/terrain.h>

namespace synthanim::test
{
    /**
     * @brief A pinned chain of uniform rods hanging down.
     *
     * No actuation, damping, limits or contacts.
     */
    Model makeRodChain(int bodies, double length, double mass);

    /**
     * @brief True when any fall probe is inside the terrain.
     */
    bool probesBelowGround(Model const& model,
        Terrain const& terrain,
        State const& state);

    /**
     * @brief Largest |E - E0| of an unactuated chain released from 1 rad.
     */
    double maxEnergyError(Model const& model, double dt, double seconds);

    /**
     * @brief restState, then settled with rest controls.
     */
    State settledState(Model const& model,
        Terrain const& terrain,
        double seconds,
        double dt = 0.001);
} // namespace synthanim::test
