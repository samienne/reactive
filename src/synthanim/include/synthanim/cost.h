#pragma once

#include "dynamics.h"
#include "model.h"
#include "spline.h"
#include "state.h"
#include "terrain.h"

#include <cstddef>
#include <string>

namespace synthanim
{
    /**
     * @brief Weight of each cost term; a zero weight disables the term.
     *
     * The stance terms cover the rear-foot contacts (heel and ball) of
     * every foot but the swingFoot, so the toes bend freely:
     * stanceFlat charges their squared height above the terrain,
     * stanceMotion their squared velocity, in contact or not. effort,
     * restPose, torqueRate and smoothness skip joints without an
     * actuator. torqueRate charges the squared rate of change of each
     * actuator torque over its strength, from a rollout's second step on.
     *
     * settle charges, from Goal::settleTime on, the centre of mass's
     * horizontal distance outside the middle fifth of the span from the
     * foremost heel to the rearmost toe tip, its horizontal velocity
     * times kSettleTime and the root pitch times kSettleLength, all
     * squared, its weight rising linearly from 0 over kSettleRamp.
     *
     * goalLinear is a length, not a weight: footGoal and closeGoal add
     * goalLinear times the heel's horizontal distance from its target,
     * smoothed over a millimetre, to its square, so their pull stays at
     * small distances.
     *
     * stabilityMargin charges, while no foot swings, the squared shortfall
     * of the extrapolated centre of mass's margin to the edge of the
     * active contacts below kMarginThreshold, and kMarginOutside times the
     * squared margin when it is outside. contactMargin charges, for the
     * active rear-foot contacts of every foot but the swingFoot, the
     * squared shortfall of the normal force below kLiftForce times the
     * body weight as a fraction of it, plus the squared excess of tangent
     * over mu times normal force above kSlipRatio, over 1 - kSlipRatio.
     */
    struct CostWeights
    {
        double comHeight = 100.0;
        double upright = 10.0;
        double headSteady = 1.0;
        double comOverSupport = 50.0;
        double comVelocity = 5.0;
        double effort = 0.1;
        double smoothness = 0.01;
        double slip = 10.0;
        double restPose = 0.5;
        double footGoal = 0.0;
        double closeGoal = 0.0;
        double stanceFlat = 2000.0;
        double stanceMotion = 10.0;
        double torqueRate = 0.001;
        double fall = 1000.0;
        double settle = 0.0;
        double goalLinear = 0.0;
        double stabilityMargin = 1000.0;
        double contactMargin = 0.0;
    };

    /**
     * @brief Scales that turn velocity and pitch into lengths for settle,
     * and the time its weight takes to rise.
     */
    constexpr double kSettleTime = 0.3;
    constexpr double kSettleLength = 0.5;
    constexpr double kSettleRamp = 0.6;

    /**
     * @brief Shape of the stabilityMargin and contactMargin terms.
     */
    constexpr double kMarginThreshold = 0.04;
    constexpr double kMarginOutside = 10.0;
    constexpr double kLiftForce = 0.1;
    constexpr double kSlipRatio = 0.7;

    /**
     * @brief What the motion should achieve.
     *
     * standHeight is the desired centre-of-mass height. stepFoot selects
     * the foot whose heel should reach footGoalX, with heel and ball on
     * the terrain, from footGoalTime on; -1 for none.
     *
     * closeFoot, when not -1, makes the closing step: that foot leaves
     * the stance terms at closeStartTime and its heel should reach
     * closeGoalX, flat, from closeGoalTime on. It must differ from
     * stepFoot, and closeStartTime must not be after closeGoalTime.
     *
     * settleTime is when the settle term starts to rise.
     */
    struct Goal
    {
        double standHeight;
        int stepFoot;
        double footGoalX;
        double footGoalTime;
        int closeFoot = -1;
        double closeGoalX = 0.0;
        double closeStartTime = 0.0;
        double closeGoalTime = 0.0;
        double settleTime = 0.0;
    };

    /**
     * @brief Checks the goal against the model's feet.
     *
     * @return An empty string when valid, otherwise what is wrong.
     */
    std::string validate(Model const& model, Goal const& goal);

    /**
     * @brief The foot left out of the stance terms at time, or -1.
     *
     * Goal::stepFoot until Goal::closeStartTime, then Goal::closeFoot
     * until Goal::closeGoalTime, then none. Without a closeFoot it is
     * always the stepFoot.
     */
    int swingFoot(Goal const& goal, double time);

    /**
     * @brief One term of the running cost.
     */
    enum class Term
    {
        ComHeight,
        Upright,
        HeadSteady,
        ComOverSupport,
        ComVelocity,
        Effort,
        Smoothness,
        Slip,
        RestPose,
        FootGoal,
        StanceFlat,
        StanceMotion,
        TorqueRate,
        CloseGoal,
        Settle,
        StabilityMargin,
        ContactMargin,
        Fall,
        Count
    };

    constexpr std::size_t kTermCount = std::size_t(Term::Count);

    /**
     * @brief Short name of a term, for printing.
     */
    char const* termName(Term term);

    /**
     * @brief Weighted value of every term and their sum.
     */
    struct CostTerms
    {
        std::array<double, kTermCount> value;
        double total;
    };

    /**
     * @brief Integrates the running cost of a rollout, one step at a time.
     */
    class CostAccumulator
    {
    public:
        CostAccumulator(Model const& model,
            Terrain const& terrain,
            Goal const& goal,
            CostWeights const& weights);

        /**
         * @brief Adds the running cost of the state after a step of dt.
         */
        void addStep(State const& state, StepInfo const& info, double dt);
        void addStep(Kinematics const& kin,
            State const& state,
            StepInfo const& info,
            double dt);

        /**
         * @brief Charges a fall for the part of the horizon not simulated.
         */
        void addFall(double remainingTime);

        /**
         * @brief Adds the cost of the spline's knot-to-knot curvature.
         */
        void addSmoothness(ControlSpline const& spline);

        CostTerms const& terms() const;

    private:
        void add(Term term, double value);
        void addStance(Kinematics const& kin, int swing, double dt);
        void addSettle(Kinematics const& kin, double dt);
        void addStabilityMargin(Kinematics const& kin,
            StepInfo const& info,
            double dt);
        void addContactMargin(StepInfo const& info, int swing, double dt);
        double footTarget(Kinematics const& kin,
            int foot,
            double targetX) const;

        Model const& model_;
        Terrain const& terrain_;
        Goal const& goal_;
        CostWeights const& weights_;
        CostTerms terms_;
        std::array<double, kMaxJoints> previousLoad_;
        bool hasPreviousLoad_ = false;
        double weightForce_;
    };

    /**
     * @brief True when any fall probe is inside the terrain.
     */
    bool hasFallen(Model const& model,
        Terrain const& terrain,
        Kinematics const& kin);
    bool hasFallen(Model const& model,
        Terrain const& terrain,
        State const& state);
} // namespace synthanim
