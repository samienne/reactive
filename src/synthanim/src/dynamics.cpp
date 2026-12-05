#include <Eigen/Cholesky>
#include <synthanim/dynamics.h>

#include <algorithm>
#include <cmath>

namespace synthanim
{
    namespace
    {
        constexpr int kMaxJacobianColumns = kMaxBodies + 2;

        Vec2 rotate(Vec2 cosSin, Vec2 v)
        {
            return { cosSin.x * v.x - cosSin.y * v.y,
                cosSin.y * v.x + cosSin.x * v.y };
        }

        Vec2 localCom(Bone const& bone)
        {
            return bone.length * bone.comFraction * bone.axis + bone.comOffset;
        }

        int rotationalDof(Kinematics const& kin, int body)
        {
            return body == 0 ? kin.rootDofs - 1 : kin.rootDofs + body - 1;
        }

        struct PointJacobian
        {
            int count;
            std::array<int, kMaxJacobianColumns> dof;
            std::array<Vec2, kMaxJacobianColumns> column;
            std::array<bool, kMaxJacobianColumns> rotational;
        };

        PointJacobian pointJacobian(Model const& model,
            Kinematics const& kin,
            int body,
            Vec2 p)
        {
            PointJacobian jac;
            jac.count = 0;
            if (model.root == RootType::Floating)
            {
                jac.dof[0] = 0;
                jac.column[0] = { 1.0, 0.0 };
                jac.rotational[0] = false;
                jac.dof[1] = 1;
                jac.column[1] = { 0.0, 1.0 };
                jac.rotational[1] = false;
                jac.count = 2;
            }

            for (int c = body;; c = model.joints[c - 1].parent)
            {
                jac.dof[jac.count] = rotationalDof(kin, c);
                jac.column[jac.count] = perp(p - kin.origin[c]);
                jac.rotational[jac.count] = true;
                ++jac.count;
                if (c == 0)
                    break;
            }
            return jac;
        }

        DofVector denseRow(PointJacobian const& jac, Vec2 direction, int n)
        {
            DofVector row = DofVector::Zero(n);
            for (int i = 0; i < jac.count; ++i)
                row(jac.dof[i]) = dot(direction, jac.column[i]);
            return row;
        }

        void assemble(Model const& model,
            Kinematics const& kin,
            DofMatrix& mass,
            DofVector* force)
        {
            int const n = kin.dofCount;
            mass.setZero(n, n);
            if (force)
                force->setZero(n);

            Vec2 const g = { 0.0, -model.gravity };
            for (int b = 0; b < model.bodyCount; ++b)
            {
                Bone const& bone = model.bones[b];
                BodyPoint const com = { b, localCom(bone) };
                Vec2 const p = pointPosition(kin, com);
                PointJacobian const jac = pointJacobian(model, kin, b, p);
                for (int i = 0; i < jac.count; ++i)
                {
                    for (int k = 0; k < jac.count; ++k)
                    {
                        double value =
                            bone.mass * dot(jac.column[i], jac.column[k]);
                        if (jac.rotational[i] && jac.rotational[k])
                            value += bone.inertia;
                        mass(jac.dof[i], jac.dof[k]) += value;
                    }
                }

                if (force)
                {
                    Vec2 const f =
                        bone.mass * (g - pointBiasAcceleration(kin, com));
                    for (int i = 0; i < jac.count; ++i)
                        (*force)(jac.dof[i]) += dot(jac.column[i], f);
                }
            }
        }

        struct ActiveContact
        {
            int index;
            bool active;
            double depth;
            Vec2 position;
            DofVector normalRow;
            DofVector tangentRow;
            double normalVelocity;
            double tangentVelocity;
            double friction;
        };
    } // namespace

    Kinematics computeKinematics(Model const& model, State const& state)
    {
        Kinematics kin{};
        kin.rootDofs = rootDofCount(model);
        kin.dofCount = dofCount(model);

        int const thetaDof = kin.rootDofs - 1;
        if (model.root == RootType::Floating)
        {
            kin.origin[0] = { state.q[0], state.q[1] };
            kin.originVelocity[0] = { state.v[0], state.v[1] };
        }
        else
        {
            kin.origin[0] = model.pinPoint;
            kin.originVelocity[0] = { 0.0, 0.0 };
        }
        kin.originBias[0] = { 0.0, 0.0 };
        kin.angle[0] = state.q[thetaDof];
        kin.angularVelocity[0] = state.v[thetaDof];
        kin.cosSin[0] = { std::cos(kin.angle[0]), std::sin(kin.angle[0]) };

        for (int b = 1; b < model.bodyCount; ++b)
        {
            int const p = model.joints[b - 1].parent;
            int const dof = kin.rootDofs + b - 1;
            double const omega = kin.angularVelocity[p];
            Vec2 const r = rotate(kin.cosSin[p], model.joints[b - 1].attach);
            kin.origin[b] = kin.origin[p] + r;
            kin.originVelocity[b] = kin.originVelocity[p] + omega * perp(r);
            kin.originBias[b] = kin.originBias[p] - omega * omega * r;
            kin.angle[b] = kin.angle[p] + state.q[dof];
            kin.angularVelocity[b] = omega + state.v[dof];
            kin.cosSin[b] = { std::cos(kin.angle[b]), std::sin(kin.angle[b]) };
        }
        return kin;
    }

    Vec2 pointPosition(Kinematics const& kin, BodyPoint point)
    {
        return kin.origin[point.body]
            + rotate(kin.cosSin[point.body], point.local);
    }

    Vec2 pointVelocity(Kinematics const& kin, BodyPoint point)
    {
        Vec2 const r = rotate(kin.cosSin[point.body], point.local);
        return kin.originVelocity[point.body]
            + kin.angularVelocity[point.body] * perp(r);
    }

    Vec2 pointBiasAcceleration(Kinematics const& kin, BodyPoint point)
    {
        Vec2 const r = rotate(kin.cosSin[point.body], point.local);
        double const omega = kin.angularVelocity[point.body];
        return kin.originBias[point.body] - omega * omega * r;
    }

    Vec2 pointPosition(Model const& model, State const& state, BodyPoint point)
    {
        return pointPosition(computeKinematics(model, state), point);
    }

    Vec2 pointVelocity(Model const& model, State const& state, BodyPoint point)
    {
        return pointVelocity(computeKinematics(model, state), point);
    }

    Vec2 pushForce(Push const& push, double time)
    {
        if (time >= push.startTime && time < push.startTime + push.duration)
        {
            return push.force;
        }
        return { 0.0, 0.0 };
    }

    Vec2 bodyCom(Model const& model, Kinematics const& kin, int body)
    {
        return pointPosition(kin, { body, localCom(model.bones[body]) });
    }

    double totalMass(Model const& model)
    {
        double mass = 0.0;
        for (int b = 0; b < model.bodyCount; ++b)
            mass += model.bones[b].mass;
        return mass;
    }

    Vec2 centerOfMass(Model const& model, Kinematics const& kin)
    {
        Vec2 sum = { 0.0, 0.0 };
        for (int b = 0; b < model.bodyCount; ++b)
            sum = sum + model.bones[b].mass * bodyCom(model, kin, b);
        return (1.0 / totalMass(model)) * sum;
    }

    Vec2 comVelocity(Model const& model, Kinematics const& kin)
    {
        Vec2 sum = { 0.0, 0.0 };
        for (int b = 0; b < model.bodyCount; ++b)
        {
            BodyPoint const com = { b, localCom(model.bones[b]) };
            sum = sum + model.bones[b].mass * pointVelocity(kin, com);
        }
        return (1.0 / totalMass(model)) * sum;
    }

    Vec2 centerOfMass(Model const& model, State const& state)
    {
        return centerOfMass(model, computeKinematics(model, state));
    }

    Vec2 comVelocity(Model const& model, State const& state)
    {
        return comVelocity(model, computeKinematics(model, state));
    }

    double kineticEnergy(Model const& model, State const& state)
    {
        Kinematics const kin = computeKinematics(model, state);
        double energy = 0.0;
        for (int b = 0; b < model.bodyCount; ++b)
        {
            Bone const& bone = model.bones[b];
            Vec2 const v = pointVelocity(kin, { b, localCom(bone) });
            double const omega = kin.angularVelocity[b];
            energy +=
                0.5 * (bone.mass * dot(v, v) + bone.inertia * omega * omega);
        }
        return energy;
    }

    double potentialEnergy(Model const& model, State const& state)
    {
        Kinematics const kin = computeKinematics(model, state);
        double energy = 0.0;
        for (int b = 0; b < model.bodyCount; ++b)
        {
            double const y = bodyCom(model, kin, b).y;
            energy += model.bones[b].mass * model.gravity * y;
        }
        return energy;
    }

    DofMatrix massMatrix(Model const& model, State const& state)
    {
        DofMatrix mass;
        assemble(model, computeKinematics(model, state), mass, nullptr);
        return mass;
    }

    State step(Model const& model,
        Terrain const& terrain,
        State const& state,
        Controls const& controls,
        double dt,
        StepInfo* info,
        Push const* push,
        JointTorques const* jointTorque,
        Push const* extraPush)
    {
        Kinematics const kin = computeKinematics(model, state);
        int const n = kin.dofCount;
        int const rootDofs = kin.rootDofs;
        double const dt2 = dt * dt;

        DofVector const v =
            Eigen::Map<Eigen::VectorXd const>(state.v.data(), n);

        DofMatrix baseMatrix;
        DofVector baseForce;
        assemble(model, kin, baseMatrix, &baseForce);
        auto const applyPush = [&](Push const& applied)
        {
            Vec2 const f = pushForce(applied, state.time);
            if (f.x != 0.0 || f.y != 0.0)
            {
                Vec2 const p = bodyCom(model, kin, applied.body);
                PointJacobian const jac =
                    pointJacobian(model, kin, applied.body, p);
                for (int i = 0; i < jac.count; ++i)
                {
                    baseForce(jac.dof[i]) += dot(jac.column[i], f);
                }
            }
        };
        if (push)
        {
            applyPush(*push);
        }
        if (extraPush)
        {
            applyPush(*extraPush);
        }
        if (jointTorque)
        {
            for (int j = 0; j < model.jointCount; ++j)
            {
                baseForce(rootDofs + j) += (*jointTorque)[std::size_t(j)];
            }
        }

        std::array<double, kMaxJoints> pdDiagonal;
        std::array<double, kMaxJoints> pdForce;
        std::array<double, kMaxJoints> clampTorque;
        std::array<bool, kMaxJoints> saturated;
        for (int j = 0; j < model.jointCount; ++j)
        {
            Joint const& joint = model.joints[j];
            int const k = rootDofs + j;
            double const q = state.q[k];
            double const vk = state.v[k];

            double stiffness = 0.0;
            double damping = joint.damping;
            double bound = 0.0;
            if (q < joint.minAngle || q > joint.maxAngle)
            {
                stiffness = model.limits.stiffness;
                damping += model.limits.damping;
                bound = q < joint.minAngle ? joint.minAngle : joint.maxAngle;
            }
            baseMatrix(k, k) += dt * damping + dt2 * stiffness;
            baseForce(k) += stiffness * (bound - q - dt * vk) - damping * vk;
            if (joint.stiffness != 0.0)
            {
                baseMatrix(k, k) += dt2 * joint.stiffness;
                baseForce(k) +=
                    joint.stiffness * (joint.restAngle - q - dt * vk);
            }

            pdDiagonal[j] = dt * joint.kd + dt2 * joint.kp;
            pdForce[j] =
                joint.kp * (controls.target[j] - q - dt * vk) - joint.kd * vk;
            clampTorque[j] = 0.0;
            saturated[j] = false;
        }

        ContactParams const& cp = model.contact;
        int activeCount = 0;
        std::array<ActiveContact, kMaxContacts> contacts;
        std::array<Vec2, kMaxContacts> positions;
        for (int c = 0; c < model.contactCount; ++c)
        {
            BodyPoint const point = model.contacts[c];
            positions[c] = pointPosition(kin, point);
            TerrainHit const hit = queryTerrain(terrain, positions[c]);
            if (hit.depth <= 0.0)
                continue;

            ActiveContact& contact = contacts[activeCount++];
            PointJacobian const jac =
                pointJacobian(model, kin, point.body, positions[c]);
            Vec2 const tangent = { hit.normal.y, -hit.normal.x };
            contact.index = c;
            contact.active = true;
            contact.depth = hit.depth;
            contact.position = positions[c];
            contact.normalRow = denseRow(jac, hit.normal, n);
            contact.tangentRow = denseRow(jac, tangent, n);
            contact.normalVelocity = contact.normalRow.dot(v);
            contact.tangentVelocity = contact.tangentRow.dot(v);
            double const normalForce = std::max(0.0,
                cp.kn * contact.depth - cp.cn * contact.normalVelocity);
            double const vt = contact.tangentVelocity;
            contact.friction = cp.mu * normalForce
                / std::sqrt(vt * vt + cp.slipVelocity * cp.slipVelocity);
        }

        DofMatrix matrix;
        DofVector force;
        DofVector a;
        Eigen::LLT<DofMatrix> llt(n);
        int solveCount = 0;
        while (true)
        {
            ++solveCount;
            matrix = baseMatrix;
            force = baseForce;
            for (int j = 0; j < model.jointCount; ++j)
            {
                int const k = rootDofs + j;
                if (saturated[j])
                {
                    force(k) += clampTorque[j];
                }
                else
                {
                    matrix(k, k) += pdDiagonal[j];
                    force(k) += pdForce[j];
                }
            }
            for (int i = 0; i < activeCount; ++i)
            {
                ActiveContact const& contact = contacts[i];
                if (!contact.active)
                    continue;
                double const normalCoefficient = dt * cp.cn + dt2 * cp.kn;
                matrix.noalias() += normalCoefficient * contact.normalRow
                    * contact.normalRow.transpose();
                matrix.noalias() += dt * contact.friction * contact.tangentRow
                    * contact.tangentRow.transpose();
                double const vn = contact.normalVelocity;
                force += (cp.kn * (contact.depth - dt * vn) - cp.cn * vn)
                    * contact.normalRow;
                force -= contact.friction * contact.tangentVelocity
                    * contact.tangentRow;
            }

            llt.compute(matrix);
            a = llt.solve(force);

            bool contactsChanged = false;
            for (int i = 0; i < activeCount; ++i)
            {
                ActiveContact& contact = contacts[i];
                if (!contact.active)
                {
                    continue;
                }
                double const vn =
                    contact.normalVelocity + dt * contact.normalRow.dot(a);
                double const normalForce =
                    cp.kn * (contact.depth - dt * vn) - cp.cn * vn;
                if (normalForce < 0.0)
                {
                    contact.active = false;
                    contactsChanged = true;
                }
            }
            if (contactsChanged)
            {
                for (int j = 0; j < model.jointCount; ++j)
                {
                    saturated[j] = false;
                }
                continue;
            }

            bool jointsChanged = false;
            for (int j = 0; j < model.jointCount; ++j)
            {
                if (saturated[j])
                {
                    continue;
                }
                double const torque =
                    pdForce[j] - pdDiagonal[j] * a(rootDofs + j);
                double const strength = model.joints[j].strength;
                if (std::abs(torque) > strength)
                {
                    saturated[j] = true;
                    clampTorque[j] = std::copysign(strength, torque);
                    jointsChanged = true;
                }
            }
            if (!jointsChanged)
            {
                break;
            }
        }

        State next;
        next.time = state.time + dt;
        for (int k = 0; k < n; ++k)
        {
            next.v[k] = state.v[k] + dt * a(k);
            next.q[k] = state.q[k] + dt * next.v[k];
        }
        for (int k = n; k < kMaxDof; ++k)
        {
            next.q[k] = 0.0;
            next.v[k] = 0.0;
        }

        if (info)
        {
            info->solveCount = solveCount;
            for (int j = 0; j < kMaxJoints; ++j)
            {
                info->saturated[j] = j < model.jointCount && saturated[j];
                info->actuatorTorque[j] = 0.0;
                if (j >= model.jointCount)
                    continue;
                info->actuatorTorque[j] = saturated[j]
                    ? clampTorque[j]
                    : pdForce[j] - pdDiagonal[j] * a(rootDofs + j);
            }
            for (int c = 0; c < kMaxContacts; ++c)
            {
                Vec2 const p =
                    c < model.contactCount ? positions[c] : Vec2{ 0.0, 0.0 };
                info->contacts[c] = { false, p, 0.0, 0.0, 0.0 };
            }
            for (int i = 0; i < activeCount; ++i)
            {
                ActiveContact const& contact = contacts[i];
                ContactInfo& out = info->contacts[contact.index];
                double const vt =
                    contact.tangentVelocity + dt * contact.tangentRow.dot(a);
                out.tangentVelocity = vt;
                if (!contact.active)
                    continue;
                double const vn =
                    contact.normalVelocity + dt * contact.normalRow.dot(a);
                out.active = true;
                out.normalForce =
                    cp.kn * (contact.depth - dt * vn) - cp.cn * vn;
                out.tangentForce = -contact.friction * vt;
            }
        }
        return next;
    }
} // namespace synthanim
