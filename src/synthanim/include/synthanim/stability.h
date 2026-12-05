#pragma once

#include "conditions.h"
#include "dynamics.h"
#include "model.h"
#include "state.h"
#include "terrain.h"

#include <vector>

namespace synthanim
{
    /**
     * @brief Horizontal extent of the contacting points and their mean
     * height.
     *
     * empty when no point is in contact.
     */
    struct Support
    {
        bool empty;
        double lo;
        double hi;
        double height;
    };

    /**
     * @brief The support of a step's active contacts.
     */
    Support supportOf(Model const& model, StepInfo const& info);

    /**
     * @brief The support of the contact points within tolerance of the
     * terrain surface.
     */
    Support supportOf(Model const& model,
        Terrain const& terrain,
        Kinematics const& kin,
        double tolerance);

    /**
     * @brief Horizontal position of the extrapolated centre of mass.
     *
     * x + vx / w0 with w0 = sqrt(gravity / l) and l the height of com
     * above groundHeight (Hof 2005).
     */
    double extrapolatedCom(Vec2 com,
        Vec2 velocity,
        double gravity,
        double groundHeight);

    /**
     * @brief Distance from xcom to the nearer edge of the support.
     *
     * Negative when xcom is outside the support.
     */
    double stabilityMargin(double xcom, Support const& support);

    /**
     * @brief The margin of the model's extrapolated centre of mass.
     */
    double stabilityMargin(Model const& model,
        Kinematics const& kin,
        Support const& support);

    /**
     * @brief Thresholds of hasRecovered over its rest window.
     */
    struct RecoveryLimits
    {
        double window = 0.5;
        double pitch = 0.15;
        double contactSpeed = 0.05;
        double comTravel = 0.01;
    };

    /**
     * @brief True when no state has fallen and the body rests over the
     * final window.
     *
     * At rest: the states span the last limits.window seconds, and in
     * each of them the root pitch and the speed of every contact point
     * inside the terrain are below the limits. The centre of mass moves
     * less than limits.comTravel horizontally over the window.
     */
    bool hasRecovered(Model const& model,
        Terrain const& terrain,
        std::vector<State> const& states,
        RecoveryLimits const& limits = {});

    /**
     * @brief The smallest stability margin of the states from fromTime on.
     *
     * The support is the contact points within a millimetre of the
     * terrain; states without support are skipped. A large value when no
     * state has support.
     */
    double minStabilityMargin(Model const& model,
        Terrain const& terrain,
        std::vector<State> const& states,
        double fromTime);

    /**
     * @brief How the fixed controls absorb a push.
     *
     * Deviations are the horizontal distance between the centres of mass
     * of the pushed and the unpushed replay: initial at the push's end,
     * peak over the test, residual at its end.
     */
    struct BumpResult
    {
        bool fell;
        double initial;
        double peak;
        double residual;
    };

    /**
     * @brief Replays the controls with and without push, no re-planning.
     *
     * Both replays start from the first state at or after push.startTime
     * and run for duration seconds of dt steps; controls[i] drives the
     * step from states[i], holding the last controls past the end. A
     * fall stops the pushed replay and leaves peak and residual at the
     * fall.
     *
     * Both replays have the run's push and committed motor noise from
     * conditions, so push is their only difference. With motor noise,
     * states must begin at the run's first state and dt must be the
     * run's.
     */
    BumpResult bumpTest(Model const& model,
        Terrain const& terrain,
        std::vector<State> const& states,
        std::vector<Controls> const& controls,
        double dt,
        Push const& push,
        double duration,
        Conditions const& conditions = {});
} // namespace synthanim
