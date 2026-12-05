#pragma once

#include "conditions.h"
#include "cost.h"
#include "dynamics.h"
#include "model.h"
#include "spline.h"
#include "state.h"
#include "terrain.h"

#include <vector>

namespace synthanim
{
    /**
     * @brief Per-thread scratch for rollout.
     *
     * Reuse it so that rollouts do not allocate.
     */
    struct Workspace
    {
        std::vector<State> states;
    };

    /**
     * @brief One rollout.
     *
     * Simulates `steps` steps of dt from start, driven by the spline and
     * pushed by push when it is not null. When noise and noiseState are
     * both set, motor noise drawn from noiseState is added to the joint
     * torques and noiseState advances. The pointers must outlive the
     * call.
     */
    struct RolloutInput
    {
        Model const* model;
        Terrain const* terrain;
        State start;
        ControlSpline const* spline;
        int steps;
        double dt;
        Goal const* goal;
        CostWeights const* weights;
        Push const* push;
        MotorNoise const* noise = nullptr;
        MotorNoiseState* noiseState = nullptr;
    };

    /**
     * @brief The cost of a rollout and how far it got.
     *
     * stepsRun is below the requested steps only when the motion fell; end
     * is the last simulated state.
     */
    struct RolloutResult
    {
        CostTerms cost;
        int stepsRun;
        bool fell;
        State end;
    };

    /**
     * @brief Simulates and scores a rollout, stopping early on a fall.
     *
     * The visited states, start included, are left in
     * workspace.states[0 .. stepsRun]. Allocates only when the workspace is
     * smaller than steps + 1 states.
     */
    RolloutResult rollout(RolloutInput const& input, Workspace& workspace);
} // namespace synthanim
