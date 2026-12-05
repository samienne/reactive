#pragma once

#include "model.h"
#include "state.h"
#include "terrain.h"

#include <Eigen/Core>

#include <array>

namespace synthanim
{
    using DofMatrix = Eigen::
        Matrix<double, Eigen::Dynamic, Eigen::Dynamic, 0, kMaxDof, kMaxDof>;
    using DofVector = Eigen::Matrix<double, Eigen::Dynamic, 1, 0, kMaxDof, 1>;
    using JointTorques = std::array<double, kMaxJoints>;

    /**
     * @brief An external force on one body's centre of mass.
     *
     * Acts during the steps that start in [startTime, startTime +
     * duration).
     */
    struct Push
    {
        int body;
        Vec2 force;
        double startTime;
        double duration;
    };

    /**
     * @brief The push's force at the time; zero outside its interval.
     */
    Vec2 pushForce(Push const& push, double time);

    /**
     * @brief Per-contact-point result of a step.
     *
     * Forces are in newtons along the terrain normal and tangent; the
     * tangent velocity is the point's velocity along the tangent after the
     * step. Inactive points report zero forces.
     */
    struct ContactInfo
    {
        bool active;
        Vec2 position;
        double normalForce;
        double tangentForce;
        double tangentVelocity;
    };

    /**
     * @brief What a step applied.
     *
     * The PD torque per joint after the strength clamp, which joints hit
     * their strength, the contacts, and the number of linear solves the
     * step needed. Every reported torque is within its joint's strength and
     * every active contact pushes.
     */
    struct StepInfo
    {
        std::array<double, kMaxJoints> actuatorTorque;
        std::array<bool, kMaxJoints> saturated;
        std::array<ContactInfo, kMaxContacts> contacts;
        int solveCount;
    };

    /**
     * @brief World-space pose and velocities of every body for one state.
     *
     * Body origins are the proximal joints. originBias is the
     * velocity-product part of each origin's acceleration.
     */
    struct Kinematics
    {
        int rootDofs;
        int dofCount;
        std::array<double, kMaxBodies> angle;
        std::array<double, kMaxBodies> angularVelocity;
        std::array<Vec2, kMaxBodies> origin;
        std::array<Vec2, kMaxBodies> originVelocity;
        std::array<Vec2, kMaxBodies> originBias;
        std::array<Vec2, kMaxBodies> cosSin;
    };

    /**
     * @brief Advances the state by dt seconds.
     *
     * Pure and thread-safe; does not allocate. Joints follow
     * controls.target through their PD gains, limited by strength.
     *
     * @param info When not null, receives what the step applied.
     * @param push When not null, its force at state.time is applied.
     * @param jointTorque When not null, added to each joint's torque
     * outside the strength limit.
     * @param extraPush When not null, applied like push, on top of it.
     */
    State step(Model const& model,
        Terrain const& terrain,
        State const& state,
        Controls const& controls,
        double dt,
        StepInfo* info = nullptr,
        Push const* push = nullptr,
        JointTorques const* jointTorque = nullptr,
        Push const* extraPush = nullptr);

    /**
     * @brief The kinematics of every body at the state.
     */
    Kinematics computeKinematics(Model const& model, State const& state);

    /**
     * @brief World position of a body point.
     */
    Vec2 pointPosition(Kinematics const& kin, BodyPoint point);

    /**
     * @brief World velocity of a body point.
     */
    Vec2 pointVelocity(Kinematics const& kin, BodyPoint point);

    /**
     * @brief The point's acceleration when all generalised accelerations
     * are zero.
     */
    Vec2 pointBiasAcceleration(Kinematics const& kin, BodyPoint point);

    Vec2 pointPosition(Model const& model, State const& state, BodyPoint point);
    Vec2 pointVelocity(Model const& model, State const& state, BodyPoint point);

    /**
     * @brief Centre of mass of one body, in world space.
     */
    Vec2 bodyCom(Model const& model, Kinematics const& kin, int body);

    /**
     * @brief Centre of mass of the whole model, in world space.
     */
    Vec2 centerOfMass(Model const& model, Kinematics const& kin);

    /**
     * @brief Velocity of the whole model's centre of mass.
     */
    Vec2 comVelocity(Model const& model, Kinematics const& kin);
    Vec2 centerOfMass(Model const& model, State const& state);
    Vec2 comVelocity(Model const& model, State const& state);

    /**
     * @brief Sum of the body masses, in kg.
     */
    double totalMass(Model const& model);

    /**
     * @brief Kinetic energy summed over the bodies, in joules.
     */
    double kineticEnergy(Model const& model, State const& state);

    /**
     * @brief Gravitational potential energy relative to y = 0, in joules.
     */
    double potentialEnergy(Model const& model, State const& state);

    /**
     * @brief The joint-space mass matrix at the state's configuration.
     */
    DofMatrix massMatrix(Model const& model, State const& state);
} // namespace synthanim
