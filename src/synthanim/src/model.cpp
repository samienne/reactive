#include <synthanim/model.h>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace synthanim
{
    namespace
    {
        void copyName(char (&out)[16], char const* name)
        {
            for (std::size_t i = 0; name[i] && i + 1 < sizeof(out); ++i)
                out[i] = name[i];
        }

        Bone makeBone(char const* name,
            double length,
            Vec2 axis,
            double mass,
            double comFraction,
            Vec2 comOffset,
            double radiusOfGyration)
        {
            Bone bone{};
            copyName(bone.name, name);
            bone.length = length;
            bone.axis = axis;
            bone.mass = mass;
            bone.comFraction = comFraction;
            bone.comOffset = comOffset;
            double const rg = radiusOfGyration * length;
            bone.inertia = mass * rg * rg;
            return bone;
        }

        Joint makeJoint(char const* name,
            int parent,
            Vec2 attach,
            double rest,
            double minAngle,
            double maxAngle,
            double strength,
            double kp,
            double kd)
        {
            Joint joint{};
            copyName(joint.name, name);
            joint.parent = parent;
            joint.attach = attach;
            joint.restAngle = rest;
            joint.minAngle = minAngle;
            joint.maxAngle = maxAngle;
            joint.strength = strength;
            joint.kp = kp;
            joint.kd = kd;
            joint.damping = 1.0;
            return joint;
        }
    } // namespace

    int dofCount(Model const& model)
    {
        return rootDofCount(model) + model.jointCount;
    }

    int rootDofCount(Model const& model)
    {
        return model.root == RootType::Floating ? 3 : 1;
    }

    Model makeHumanBiped(double height, double mass)
    {
        double const torsoLength = 0.288 * height;
        double const thighLength = 0.245 * height;
        double const shinLength = 0.246 * height;
        double const footLength = 0.152 * height;
        double const ankleHeight = 0.039 * height;
        double const heelBack = 0.0286 * height;
        Vec2 const footCom = { 0.04 * height, -0.023 * height };
        Vec2 const down = { 0.0, -1.0 };

        Model model{};
        model.root = RootType::Floating;
        model.bodyCount = 7;
        model.jointCount = 6;
        model.bones[kTorso] = makeBone("torso",
            torsoLength,
            { 0.0, 1.0 },
            0.678 * mass,
            0.626,
            {},
            0.496);

        for (int side = 0; side < 2; ++side)
        {
            int const thigh = side == 0 ? kThighL : kThighR;
            model.bones[thigh] = makeBone(side == 0 ? "thighL" : "thighR",
                thighLength,
                down,
                0.100 * mass,
                0.433,
                {},
                0.323);
            model.bones[thigh + 1] = makeBone(side == 0 ? "shinL" : "shinR",
                shinLength,
                down,
                0.0465 * mass,
                0.433,
                {},
                0.302);
            model.bones[thigh + 2] = makeBone(side == 0 ? "footL" : "footR",
                footLength,
                { 1.0, 0.0 },
                0.0145 * mass,
                0.0,
                footCom,
                0.475);

            int const hip = side == 0 ? kHipL : kHipR;
            model.joints[hip] = makeJoint(side == 0 ? "hipL" : "hipR",
                kTorso,
                {},
                0.0,
                -0.5,
                2.1,
                200.0,
                2400.0,
                120.0);
            model.joints[hip + 1] = makeJoint(side == 0 ? "kneeL" : "kneeR",
                thigh,
                thighLength * down,
                -0.10,
                -2.4,
                0.0,
                200.0,
                2400.0,
                100.0);
            model.joints[hip + 2] = makeJoint(side == 0 ? "ankleL" : "ankleR",
                thigh + 1,
                shinLength * down,
                0.10,
                -0.87,
                0.35,
                120.0,
                1800.0,
                80.0);

            int const foot = thigh + 2;
            model.contacts[2 * side] = { foot, { -heelBack, -ankleHeight } };
            model.contacts[2 * side + 1] = { foot,
                { footLength - heelBack, -ankleHeight } };
        }
        model.contactCount = 4;

        model.head = { kTorso, { 0.0, 0.394 * height } };
        model.probeCount = 4;
        model.fallProbes[0] = { kTorso, {} };
        model.fallProbes[1] = model.head;
        model.fallProbes[2] = { kShinL, {} };
        model.fallProbes[3] = { kShinR, {} };

        model.contact = { 1.0e5, 2000.0, 0.9, 0.005 };
        model.limits = { 10000.0, 20.0 };
        model.gravity = 9.81;
        return model;
    }

    EffortTone effortTone(double effort)
    {
        double const e = std::clamp(effort, 0.0, 1.0);
        auto const scale = [e](double relaxed, double tense)
        {
            if (e < kDefaultEffort)
            {
                return std::pow(relaxed,
                    (kDefaultEffort - e) / kDefaultEffort);
            }
            return std::pow(tense,
                (e - kDefaultEffort) / (1.0 - kDefaultEffort));
        };

        double const bend = 0.05 * (e / kDefaultEffort);
        EffortTone tone;
        tone.hip = bend - 0.05;
        tone.knee = -2.0 * bend;
        tone.ankle = bend + 0.05;
        tone.kpScale = scale(0.4, 2.0);
        tone.kdScale = std::sqrt(tone.kpScale);
        tone.effortWeightScale = scale(4.0, 0.25);
        return tone;
    }

    void applyEffort(Model& model, EffortTone const& tone)
    {
        for (int hip : { kHipL, kHipR })
        {
            model.joints[hip].restAngle = tone.hip;
            model.joints[hip + 1].restAngle = tone.knee;
            model.joints[hip + 2].restAngle = tone.ankle;
        }
        for (int j = 0; j < model.jointCount; ++j)
        {
            model.joints[j].kp *= tone.kpScale;
            model.joints[j].kd *= tone.kdScale;
        }
    }

    std::string validate(Model const& model)
    {
        if (model.bodyCount < 1 || model.bodyCount > kMaxBodies)
            return "bodyCount out of range";
        if (model.jointCount != model.bodyCount - 1)
            return "jointCount must be bodyCount - 1";
        if (dofCount(model) > kMaxDof)
            return "too many degrees of freedom";
        if (model.contactCount < 0 || model.contactCount > kMaxContacts)
            return "contactCount out of range";
        if (model.probeCount < 0 || model.probeCount > kMaxProbes)
            return "probeCount out of range";

        for (int b = 0; b < model.bodyCount; ++b)
        {
            Bone const& bone = model.bones[b];
            if (!(bone.mass > 0.0) || !(bone.inertia > 0.0))
                return std::string("body ") + bone.name + " has no mass";
        }

        for (int j = 0; j < model.jointCount; ++j)
        {
            Joint const& joint = model.joints[j];
            if (joint.parent < 0 || joint.parent > j)
                return "joint " + std::to_string(j) + " parent after child";
            if (!(joint.minAngle <= joint.restAngle)
                || !(joint.restAngle <= joint.maxAngle))
            {
                return "joint " + std::to_string(j) + " rest outside limits";
            }
        }

        auto validPoint = [&](BodyPoint p)
        {
            return p.body >= 0 && p.body < model.bodyCount;
        };
        for (int c = 0; c < model.contactCount; ++c)
        {
            if (!validPoint(model.contacts[c]))
                return "contact " + std::to_string(c) + " on no body";
        }
        for (int p = 0; p < model.probeCount; ++p)
        {
            if (!validPoint(model.fallProbes[p]))
                return "fall probe " + std::to_string(p) + " on no body";
        }
        if (!validPoint(model.head))
            return "head on no body";

        return {};
    }
} // namespace synthanim
