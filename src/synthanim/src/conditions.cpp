#include <synthanim/conditions.h>

#include <cmath>

namespace synthanim
{
    namespace
    {
        constexpr uint32_t kCommittedNoise = 0xFFFFFFFEu;
    } // namespace

    MotorNoiseState startMotorNoise(uint64_t seed)
    {
        MotorNoiseState state;
        state.rng = Rng{ seed };
        state.filtered.fill(0.0);
        state.torque.fill(0.0);
        return state;
    }

    JointTorques nextMotorNoise(MotorNoise const& noise,
        MotorNoiseState& state,
        int jointCount,
        double dt)
    {
        double const decay = std::exp(-dt / noise.timeConstant);
        double const drive = std::sqrt(1.0 - decay * decay);
        JointTorques torque;
        torque.fill(0.0);
        for (int j = 0; j < jointCount; ++j)
        {
            double& filtered = state.filtered[std::size_t(j)];
            filtered = decay * filtered + drive * state.rng.normal();
            double const sd = noise.scale
                * (std::abs(state.torque[std::size_t(j)]) + noise.floorTorque);
            torque[std::size_t(j)] = sd * filtered;
        }
        return torque;
    }

    MotorNoiseState startCommittedNoise(Conditions const& conditions)
    {
        return startMotorNoise(seedFor(conditions.noiseSeed,
            kCommittedNoise,
            kCommittedNoise,
            0));
    }

    Push const* knownPush(Conditions const& conditions,
        double time,
        double dt)
    {
        if (!conditions.hasPush)
        {
            return nullptr;
        }
        Push const& push = conditions.push;
        bool const known = conditions.reactionDelay < 0.0
            ? push.startTime + 0.5 * dt <= time
            : push.startTime + conditions.reactionDelay <= time + 0.5 * dt;
        return known ? &push : nullptr;
    }
} // namespace synthanim
