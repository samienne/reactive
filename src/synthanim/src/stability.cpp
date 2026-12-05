#include <synthanim/stability.h>

#include <synthanim/cost.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace synthanim
{
    namespace
    {
        void include(Support& support, Vec2 point)
        {
            if (support.empty)
            {
                support = { false, point.x, point.x, 0.0 };
            }
            support.lo = std::min(support.lo, point.x);
            support.hi = std::max(support.hi, point.x);
            support.height += point.y;
        }

        void finish(Support& support, int count)
        {
            if (count > 0)
            {
                support.height /= count;
            }
        }
    } // namespace

    Support supportOf(Model const& model, StepInfo const& info)
    {
        Support support{ true, 0.0, 0.0, 0.0 };
        int count = 0;
        for (int c = 0; c < model.contactCount; ++c)
        {
            if (info.contacts[c].active)
            {
                include(support, info.contacts[c].position);
                ++count;
            }
        }
        finish(support, count);
        return support;
    }

    Support supportOf(Model const& model,
        Terrain const& terrain,
        Kinematics const& kin,
        double tolerance)
    {
        Support support{ true, 0.0, 0.0, 0.0 };
        int count = 0;
        for (int c = 0; c < model.contactCount; ++c)
        {
            Vec2 const p = pointPosition(kin, model.contacts[c]);
            if (queryTerrain(terrain, p).depth > -tolerance)
            {
                include(support, p);
                ++count;
            }
        }
        finish(support, count);
        return support;
    }

    double extrapolatedCom(Vec2 com,
        Vec2 velocity,
        double gravity,
        double groundHeight)
    {
        double const height = std::max(1e-3, com.y - groundHeight);
        return com.x + velocity.x / std::sqrt(gravity / height);
    }

    double stabilityMargin(double xcom, Support const& support)
    {
        return std::min(xcom - support.lo, support.hi - xcom);
    }

    double stabilityMargin(Model const& model,
        Kinematics const& kin,
        Support const& support)
    {
        double const xcom = extrapolatedCom(centerOfMass(model, kin),
            comVelocity(model, kin),
            model.gravity,
            support.height);
        return stabilityMargin(xcom, support);
    }

    bool hasRecovered(Model const& model,
        Terrain const& terrain,
        std::vector<State> const& states,
        RecoveryLimits const& limits)
    {
        if (states.empty())
        {
            return false;
        }
        for (State const& state : states)
        {
            if (hasFallen(model, terrain, state))
            {
                return false;
            }
        }
        Kinematics const kin = computeKinematics(model, states.back());
        if (std::abs(kin.angle[0]) >= limits.pitch)
        {
            return false;
        }
        for (int c = 0; c < model.contactCount; ++c)
        {
            Vec2 const v = pointVelocity(kin, model.contacts[c]);
            if (std::sqrt(dot(v, v)) >= limits.contactSpeed)
            {
                return false;
            }
        }
        Vec2 const v = comVelocity(model, kin);
        return std::sqrt(dot(v, v)) < limits.comSpeed;
    }

    double minStabilityMargin(Model const& model,
        Terrain const& terrain,
        std::vector<State> const& states,
        double fromTime)
    {
        double result = std::numeric_limits<double>::max();
        for (State const& state : states)
        {
            if (state.time < fromTime)
            {
                continue;
            }
            Kinematics const kin = computeKinematics(model, state);
            Support const support = supportOf(model, terrain, kin, 1e-3);
            if (!support.empty)
            {
                result = std::min(result,
                    stabilityMargin(model, kin, support));
            }
        }
        return result;
    }

    BumpResult bumpTest(Model const& model,
        Terrain const& terrain,
        std::vector<State> const& states,
        std::vector<Controls> const& controls,
        Push const& push,
        double duration)
    {
        BumpResult result{ false, 0.0, 0.0, 0.0 };
        if (states.size() < 2 || controls.empty())
        {
            return result;
        }
        double const dt = states[1].time - states[0].time;
        std::size_t start = 0;
        while (start + 1 < states.size()
            && states[start].time < push.startTime)
        {
            ++start;
        }
        int const steps = int(std::lround(duration / dt));
        int const pushSteps = int(std::lround(push.duration / dt));
        State reference = states[start];
        State pushed = reference;
        for (int i = 0; i < steps; ++i)
        {
            Controls const& c =
                controls[std::min(start + i, controls.size() - 1)];
            reference = step(model, terrain, reference, c, dt);
            pushed = step(model, terrain, pushed, c, dt, nullptr, &push);
            double const deviation = std::abs(
                centerOfMass(model, pushed).x
                - centerOfMass(model, reference).x);
            if (i + 1 == pushSteps)
            {
                result.initial = deviation;
            }
            result.peak = std::max(result.peak, deviation);
            result.residual = deviation;
            if (hasFallen(model, terrain, pushed))
            {
                result.fell = true;
                break;
            }
        }
        return result;
    }
} // namespace synthanim
