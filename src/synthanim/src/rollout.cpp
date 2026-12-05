#include <synthanim/dynamics.h>
#include <synthanim/rollout.h>

#include <cstddef>

namespace synthanim
{
    RolloutResult rollout(RolloutInput const& input, Workspace& workspace)
    {
        Model const& model = *input.model;
        Terrain const& terrain = *input.terrain;
        ControlSpline const& spline = *input.spline;
        if (workspace.states.size() < std::size_t(input.steps) + 1)
            workspace.states.resize(std::size_t(input.steps) + 1);

        CostAccumulator cost(model, terrain, *input.goal, *input.weights);
        State state = input.start;
        workspace.states[0] = state;

        RolloutResult result;
        result.fell = false;
        result.stepsRun = 0;
        StepInfo info;
        bool const noisy = input.noise && input.noiseState
            && input.noise->scale > 0.0;
        JointTorques noiseTorque{};
        while (result.stepsRun < input.steps)
        {
            Controls const controls = evaluate(spline, state.time);
            if (noisy)
            {
                noiseTorque = nextMotorNoise(*input.noise,
                    *input.noiseState,
                    model.jointCount,
                    input.dt);
                for (int j = 0; j < model.jointCount; ++j)
                {
                    if (!isActuated(model.joints[j]))
                    {
                        noiseTorque[std::size_t(j)] = 0.0;
                    }
                }
            }
            state = step(model,
                terrain,
                state,
                controls,
                input.dt,
                &info,
                input.push,
                noisy ? &noiseTorque : nullptr);
            if (noisy)
            {
                input.noiseState->torque = info.actuatorTorque;
            }
            ++result.stepsRun;
            workspace.states[result.stepsRun] = state;

            Kinematics const kin = computeKinematics(model, state);
            cost.addStep(kin, state, info, input.dt);
            if (hasFallen(model, terrain, kin))
            {
                result.fell = true;
                cost.addFall((input.steps - result.stepsRun) * input.dt);
                break;
            }
        }
        cost.addSmoothness(spline);

        result.cost = cost.terms();
        result.end = state;
        return result;
    }
} // namespace synthanim
