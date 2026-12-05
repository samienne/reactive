#pragma once

#include "dynamics.h"
#include "random.h"

#include <array>
#include <cstdint>

namespace synthanim
{
    /**
     * @brief Signal-dependent joint torque noise.
     *
     * Each joint's noise has standard deviation scale * (|torque| +
     * floorTorque), torque being the joint's actuator torque of the
     * previous step, and is low-pass filtered with timeConstant seconds.
     */
    struct MotorNoise
    {
        double scale = 0.0;
        double floorTorque = 5.0;
        double timeConstant = 0.05;
    };

    /**
     * @brief The running state of one motor noise realisation.
     */
    struct MotorNoiseState
    {
        Rng rng;
        JointTorques filtered;
        JointTorques torque;
    };

    /**
     * @brief A realisation that starts from zero noise and zero torque.
     */
    MotorNoiseState startMotorNoise(uint64_t seed);

    /**
     * @brief Advances the realisation by dt.
     *
     * @return The noise torque per joint for the next step.
     */
    JointTorques nextMotorNoise(MotorNoise const& noise,
        MotorNoiseState& state,
        int jointCount,
        double dt);

    /**
     * @brief step with the next motor noise of realisation on the
     * actuated joints.
     *
     * Feeds the step's actuator torque back into realisation. info may
     * be null.
     */
    State noisyStep(Model const& model,
        Terrain const& terrain,
        State const& state,
        Controls const& controls,
        double dt,
        MotorNoise const& noise,
        MotorNoiseState& realisation,
        StepInfo* info = nullptr,
        Push const* push = nullptr,
        Push const* extraPush = nullptr);

    /**
     * @brief How a robust evaluation combines its rollouts' costs.
     */
    enum class RobustMode : uint32_t
    {
        Mean,
        Worst
    };

    /**
     * @brief The disturbances of a search and what its planner knows.
     *
     * The committed motion always has the push and the motor noise. The
     * planner learns of the push reactionDelay seconds after its start;
     * a negative delay means at the first window that starts after it.
     * The planner never knows the noise realisation; with robustSamples
     * above 1 it scores each candidate over that many realisations.
     * noiseSeed selects the committed realisation, independently of the
     * search's seed.
     */
    struct Conditions
    {
        bool hasPush = false;
        Push push{};
        double reactionDelay = -1.0;
        MotorNoise motorNoise;
        uint64_t noiseSeed = 1;
        int robustSamples = 1;
        RobustMode robustMode = RobustMode::Mean;
    };

    /**
     * @brief The realisation of the committed motion's motor noise.
     */
    MotorNoiseState startCommittedNoise(Conditions const& conditions);

    /**
     * @brief The push as the planner knows it at the time; null before it
     * learns of it.
     */
    Push const* knownPush(Conditions const& conditions,
        double time,
        double dt);
} // namespace synthanim
