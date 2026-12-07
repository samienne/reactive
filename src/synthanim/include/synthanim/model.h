#pragma once

#include <array>
#include <string>

namespace synthanim
{
    constexpr int kMaxBodies = 10;
    constexpr int kMaxJoints = 9;
    constexpr int kMaxDof = 12;
    constexpr int kMaxContacts = 8;
    constexpr int kMaxProbes = 8;
    constexpr int kMaxKnots = 16;
    constexpr int kMaxBoxes = 8;

    /**
     * @brief A planar vector.
     */
    struct Vec2
    {
        double x;
        double y;
    };

    constexpr Vec2 operator+(Vec2 a, Vec2 b)
    {
        return { a.x + b.x, a.y + b.y };
    }

    constexpr Vec2 operator-(Vec2 a, Vec2 b)
    {
        return { a.x - b.x, a.y - b.y };
    }

    constexpr Vec2 operator*(double s, Vec2 a)
    {
        return { s * a.x, s * a.y };
    }

    constexpr double dot(Vec2 a, Vec2 b)
    {
        return a.x * b.x + a.y * b.y;
    }

    /**
     * @brief Rotates by +90 degrees: perp(a) = (-a.y, a.x).
     */
    constexpr Vec2 perp(Vec2 a)
    {
        return { -a.y, a.x };
    }

    /**
     * @brief One rigid body.
     *
     * Its frame has the origin at the body's proximal joint. Positions are
     * in metres, mass in kg, inertia in kg m^2 about the centre of mass.
     */
    struct Bone
    {
        char name[16];
        double length;
        Vec2 axis;
        double mass;
        double comFraction;
        Vec2 comOffset;
        double inertia;
    };

    /**
     * @brief A revolute joint; joint j moves body j + 1.
     *
     * Angles in radians, strength in N m (the largest PD torque), kp in
     * N m/rad, kd and damping in N m s/rad. Passive damping is not limited
     * by strength.
     */
    struct Joint
    {
        char name[16];
        int parent;
        Vec2 attach;
        double restAngle;
        double minAngle;
        double maxAngle;
        double strength;
        double kp;
        double kd;
        double damping;
    };

    /**
     * @brief A point fixed to a body, in that body's frame.
     */
    struct BodyPoint
    {
        int body;
        Vec2 local;
    };

    /**
     * @brief Penalty contact parameters.
     *
     * Normal stiffness kn (N/m) and damping cn (N s/m), friction
     * coefficient mu, and the slip velocity (m/s) that regularises Coulomb
     * friction.
     */
    struct ContactParams
    {
        double kn;
        double cn;
        double mu;
        double slipVelocity;
    };

    /**
     * @brief Joint-limit spring (N m/rad) and damper (N m s/rad).
     */
    struct LimitParams
    {
        double stiffness;
        double damping;
    };

    /**
     * @brief How the root body moves.
     *
     * Floating: the root has x, y and pitch. Pinned: the root only rotates
     * about Model::pinPoint.
     */
    enum class RootType
    {
        Floating,
        Pinned
    };

    /**
     * @brief A planar articulated figure.
     *
     * Trivially copyable; shared by const reference across threads.
     *
     * World x is forward, y up, angles counter-clockwise. Bodies are
     * ordered parent before child, and body 0 is the root. The generalised
     * coordinates are [x, y, theta, joint angles...] for a floating root
     * and [theta, joint angles...] for a pinned one, where (x, y) is the
     * root origin and theta its world angle.
     */
    struct Model
    {
        RootType root;
        Vec2 pinPoint;
        int bodyCount;
        int jointCount;
        std::array<Bone, kMaxBodies> bones;
        std::array<Joint, kMaxJoints> joints;
        int contactCount;
        std::array<BodyPoint, kMaxContacts> contacts;
        int probeCount;
        std::array<BodyPoint, kMaxProbes> fallProbes;
        BodyPoint head;
        ContactParams contact;
        LimitParams limits;
        double gravity;
    };

    /**
     * @brief Body indices of the biped from makeHumanBiped.
     */
    enum BipedBody
    {
        kTorso = 0,
        kThighL,
        kShinL,
        kFootL,
        kThighR,
        kShinR,
        kFootR
    };

    /**
     * @brief Joint indices of the biped from makeHumanBiped.
     */
    enum BipedJoint
    {
        kHipL = 0,
        kKneeL,
        kAnkleL,
        kHipR,
        kKneeR,
        kAnkleR
    };

    /**
     * @brief Number of generalised coordinates.
     *
     * 3 + jointCount for a floating root, 1 + jointCount for a pinned one.
     */
    int dofCount(Model const& model);

    /**
     * @brief Index of the first joint coordinate in q.
     */
    int rootDofCount(Model const& model);

    /**
     * @brief A 7-body planar human: torso (head, arms and trunk), and per
     * side thigh, shin and foot.
     *
     * Contacts are heel and toe of the left foot, then of the right foot.
     * Fall probes are the pelvis, the head and both knees. Hip flexion is
     * positive, the knee flexes negative and ankle dorsiflexion is
     * positive.
     *
     * @param height Standing height in metres.
     * @param mass Total mass in kg.
     */
    Model makeHumanBiped(double height = 1.75, double mass = 75.0);

    /**
     * @brief Checks the model's invariants.
     *
     * @return An empty string when valid, otherwise what is wrong.
     */
    std::string validate(Model const& model);
} // namespace synthanim
