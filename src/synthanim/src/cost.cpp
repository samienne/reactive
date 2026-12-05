#include <synthanim/cost.h>

#include <synthanim/stability.h>

#include <algorithm>
#include <cmath>

namespace synthanim
{
    namespace
    {
        bool onRearFoot(int contact)
        {
            return contact % kFootContactCount != kToeTipContact;
        }
    } // namespace

    char const* termName(Term term)
    {
        switch (term)
        {
        case Term::ComHeight:
            return "comHeight";
        case Term::Upright:
            return "upright";
        case Term::HeadSteady:
            return "headSteady";
        case Term::ComOverSupport:
            return "comOverSupport";
        case Term::ComVelocity:
            return "comVelocity";
        case Term::Effort:
            return "effort";
        case Term::Smoothness:
            return "smoothness";
        case Term::Slip:
            return "slip";
        case Term::RestPose:
            return "restPose";
        case Term::FootGoal:
            return "footGoal";
        case Term::StanceFlat:
            return "stanceFlat";
        case Term::StanceMotion:
            return "stanceMotion";
        case Term::TorqueRate:
            return "torqueRate";
        case Term::CloseGoal:
            return "closeGoal";
        case Term::Settle:
            return "settle";
        case Term::StabilityMargin:
            return "stabilityMargin";
        case Term::ContactMargin:
            return "contactMargin";
        case Term::Fall:
            return "fall";
        case Term::Count:
            break;
        }
        return "?";
    }

    std::string validate(Model const& model, Goal const& goal)
    {
        int const feet = footCount(model);
        if (goal.stepFoot < -1 || goal.stepFoot >= feet)
        {
            return "stepFoot is not a foot of the model";
        }
        if (goal.closeFoot < -1 || goal.closeFoot >= feet)
        {
            return "closeFoot is not a foot of the model";
        }
        if (goal.closeFoot < 0)
        {
            return {};
        }
        if (goal.closeFoot == goal.stepFoot)
        {
            return "closeFoot is the stepFoot";
        }
        if (goal.closeStartTime > goal.closeGoalTime)
        {
            return "closeStartTime is after closeGoalTime";
        }
        return {};
    }

    int swingFoot(Goal const& goal, double time)
    {
        if (goal.closeFoot < 0 || time < goal.closeStartTime)
        {
            return goal.stepFoot;
        }
        return time < goal.closeGoalTime ? goal.closeFoot : -1;
    }

    CostAccumulator::CostAccumulator(Model const& model,
        Terrain const& terrain,
        Goal const& goal,
        CostWeights const& weights) :
        model_(model),
        terrain_(terrain),
        goal_(goal),
        weights_(weights),
        terms_{},
        previousLoad_{},
        weightForce_(totalMass(model) * model.gravity)
    {
    }

    void CostAccumulator::add(Term term, double value)
    {
        terms_.value[std::size_t(term)] += value;
        terms_.total += value;
    }

    void CostAccumulator::addStep(State const& state,
        StepInfo const& info,
        double dt)
    {
        addStep(computeKinematics(model_, state), state, info, dt);
    }

    void CostAccumulator::addStep(Kinematics const& kin,
        State const& state,
        StepInfo const& info,
        double dt)
    {
        CostWeights const& w = weights_;
        Vec2 const com = centerOfMass(model_, kin);

        double const height = com.y - goal_.standHeight;
        add(Term::ComHeight, w.comHeight * dt * height * height);

        double const theta = kin.angle[0];
        double const thetaDot = kin.angularVelocity[0];
        add(Term::Upright,
            w.upright * dt * (theta * theta + 0.1 * thetaDot * thetaDot));

        double const headVy = pointVelocity(kin, model_.head).y;
        add(Term::HeadSteady, w.headSteady * dt * headVy * headVy);

        double supportX = 0.0;
        double slip = 0.0;
        int active = 0;
        for (int c = 0; c < model_.contactCount; ++c)
        {
            ContactInfo const& contact = info.contacts[c];
            if (!contact.active)
                continue;
            supportX += contact.position.x;
            slip += contact.tangentVelocity * contact.tangentVelocity;
            ++active;
        }
        if (active > 0)
        {
            double const offset = com.x - supportX / active;
            add(Term::ComOverSupport, w.comOverSupport * dt * offset * offset);
        }
        add(Term::Slip, w.slip * dt * slip);

        Vec2 const comVel = comVelocity(model_, kin);
        add(Term::ComVelocity, w.comVelocity * dt * dot(comVel, comVel));

        double effort = 0.0;
        double restPose = 0.0;
        double torqueRate = 0.0;
        int const rootDofs = kin.rootDofs;
        for (int j = 0; j < model_.jointCount; ++j)
        {
            Joint const& joint = model_.joints[j];
            if (!isActuated(joint))
            {
                continue;
            }
            double const load = info.actuatorTorque[j] / joint.strength;
            double const offset = state.q[rootDofs + j] - joint.restAngle;
            double const rate = (load - previousLoad_[j]) / dt;
            effort += load * load;
            restPose += offset * offset;
            torqueRate += rate * rate;
            previousLoad_[j] = load;
        }
        add(Term::Effort, w.effort * dt * effort);
        add(Term::RestPose, w.restPose * dt * restPose);
        if (hasPreviousLoad_)
        {
            add(Term::TorqueRate, w.torqueRate * dt * torqueRate);
        }
        hasPreviousLoad_ = true;

        if (goal_.stepFoot >= 0 && w.footGoal != 0.0
            && state.time >= goal_.footGoalTime)
        {
            add(Term::FootGoal,
                w.footGoal * dt
                    * footTarget(kin, goal_.stepFoot, goal_.footGoalX));
        }

        if (goal_.closeFoot >= 0 && w.closeGoal != 0.0
            && state.time >= goal_.closeGoalTime)
        {
            add(Term::CloseGoal,
                w.closeGoal * dt
                    * footTarget(kin, goal_.closeFoot, goal_.closeGoalX));
        }

        if (w.stanceFlat != 0.0 || w.stanceMotion != 0.0)
        {
            addStance(kin, swingFoot(goal_, state.time), dt);
        }

        if (goal_.closeFoot >= 0 && w.settle != 0.0
            && state.time >= goal_.closeGoalTime)
        {
            double const ramp = std::min(1.0,
                (state.time - goal_.closeGoalTime) / kSettleRamp);
            addSettle(kin, ramp * dt);
        }

        int const swing = swingFoot(goal_, state.time);
        if (w.stabilityMargin != 0.0 && swing < 0)
        {
            addStabilityMargin(kin, info, dt);
        }
        if (w.contactMargin != 0.0)
        {
            addContactMargin(info, swing, dt);
        }
    }

    void CostAccumulator::addStabilityMargin(Kinematics const& kin,
        StepInfo const& info,
        double dt)
    {
        Support const support = supportOf(model_, info);
        if (support.empty)
        {
            return;
        }
        double const margin = stabilityMargin(model_, kin, support);
        double const shortfall = std::max(0.0, kMarginThreshold - margin);
        double const outside = std::min(0.0, margin);
        add(Term::StabilityMargin,
            weights_.stabilityMargin * dt
                * (shortfall * shortfall
                    + kMarginOutside * outside * outside));
    }

    void CostAccumulator::addContactMargin(StepInfo const& info,
        int swing,
        double dt)
    {
        double const liftForce = kLiftForce * weightForce_;
        double const mu = model_.contact.mu;
        double sum = 0.0;
        for (int c = 0; c < model_.contactCount; ++c)
        {
            ContactInfo const& contact = info.contacts[c];
            if (footOfContact(c) == swing || !onRearFoot(c)
                || !contact.active)
            {
                continue;
            }
            double const lift =
                std::max(0.0, 1.0 - contact.normalForce / liftForce);
            double const ratio = std::abs(contact.tangentForce)
                / std::max(1e-9, mu * contact.normalForce);
            double const slip =
                std::max(0.0, ratio - kSlipRatio) / (1.0 - kSlipRatio);
            sum += lift * lift + slip * slip;
        }
        add(Term::ContactMargin, weights_.contactMargin * dt * sum);
    }

    void CostAccumulator::addSettle(Kinematics const& kin, double dt)
    {
        double rear = -1e9;
        double front = 1e9;
        for (int foot = 0; foot < footCount(model_); ++foot)
        {
            BodyPoint const& heel =
                model_.contacts[footContact(foot, kHeelContact)];
            BodyPoint const& toe =
                model_.contacts[footContact(foot, kToeTipContact)];
            rear = std::max(rear, pointPosition(kin, heel).x);
            front = std::min(front, pointPosition(kin, toe).x);
        }
        double const inset = 0.4 * std::abs(front - rear);
        double const lo = std::min(rear, front) + inset;
        double const hi = std::max(rear, front) - inset;
        double const comX = centerOfMass(model_, kin).x;
        double const offset = comX - std::clamp(comX, lo, hi);
        double const drift = kSettleTime * comVelocity(model_, kin).x;
        double const lean = kSettleLength * kin.angle[0];
        double const scale = weights_.settle * dt;
        // Three adds round the total as when these went to three terms, so
        // searches pick the same samples as before.
        add(Term::Settle, scale * offset * offset);
        add(Term::Settle, scale * drift * drift);
        add(Term::Settle, scale * lean * lean);
    }

    double CostAccumulator::footTarget(Kinematics const& kin,
        int foot,
        double targetX) const
    {
        Vec2 const heel = pointPosition(kin,
            model_.contacts[footContact(foot, kHeelContact)]);
        Vec2 const ball = pointPosition(kin,
            model_.contacts[footContact(foot, kBallContact)]);
        double const dx = heel.x - targetX;
        double const linear = weights_.goalLinear
            * (std::sqrt(dx * dx + 1e-6) - 1e-3);
        double const heelHeight =
            std::max(0.0, -queryTerrain(terrain_, heel).depth);
        double const ballHeight =
            std::max(0.0, -queryTerrain(terrain_, ball).depth);
        return dx * dx + linear + heelHeight * heelHeight
            + ballHeight * ballHeight;
    }

    void CostAccumulator::addStance(Kinematics const& kin,
        int swing,
        double dt)
    {
        double flat = 0.0;
        double motion = 0.0;
        for (int c = 0; c < model_.contactCount; ++c)
        {
            if (footOfContact(c) == swing || !onRearFoot(c))
            {
                continue;
            }
            BodyPoint const& point = model_.contacts[c];
            double const height = std::max(0.0,
                -queryTerrain(terrain_, pointPosition(kin, point)).depth);
            Vec2 const velocity = pointVelocity(kin, point);
            flat += height * height;
            motion += dot(velocity, velocity);
        }
        add(Term::StanceFlat, weights_.stanceFlat * dt * flat);
        add(Term::StanceMotion, weights_.stanceMotion * dt * motion);
    }

    void CostAccumulator::addFall(double remainingTime)
    {
        add(Term::Fall, weights_.fall * remainingTime);
    }

    void CostAccumulator::addSmoothness(ControlSpline const& spline)
    {
        double sum = 0.0;
        for (int i = 1; i + 1 < spline.knotCount; ++i)
        {
            Controls const& a = spline.knots[i - 1];
            Controls const& b = spline.knots[i];
            Controls const& c = spline.knots[i + 1];
            for (int j = 0; j < model_.jointCount; ++j)
            {
                if (!isActuated(model_.joints[j]))
                {
                    continue;
                }
                double const d = c.target[j] - 2.0 * b.target[j] + a.target[j];
                sum += d * d;
            }
        }
        add(Term::Smoothness, weights_.smoothness * sum);
    }

    CostTerms const& CostAccumulator::terms() const
    {
        return terms_;
    }

    bool hasFallen(Model const& model,
        Terrain const& terrain,
        Kinematics const& kin)
    {
        for (int p = 0; p < model.probeCount; ++p)
        {
            Vec2 const pos = pointPosition(kin, model.fallProbes[p]);
            if (queryTerrain(terrain, pos).depth > 0.0)
                return true;
        }
        return false;
    }

    bool hasFallen(Model const& model,
        Terrain const& terrain,
        State const& state)
    {
        return hasFallen(model, terrain, computeKinematics(model, state));
    }
} // namespace synthanim
