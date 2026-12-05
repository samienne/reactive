#include <synthanim/rolloutlog.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <type_traits>

namespace synthanim
{
    namespace
    {
        constexpr char kMagic[4] = { 'S', 'Y', 'N', 'A' };
        constexpr uint32_t kVersion = 10;
        constexpr uint32_t kByteOrder = 0x01020304u;
        constexpr uint32_t kModelTag = 1;
        constexpr uint32_t kGoalTag = 2;
        constexpr uint32_t kRolloutTag = 3;

        struct Writer
        {
            std::string& bytes;

            template <class T>
            void operator()(T& value)
            {
                if constexpr (std::is_arithmetic_v<T> || std::is_enum_v<T>)
                {
                    char raw[sizeof(T)];
                    std::memcpy(raw, &value, sizeof(T));
                    bytes.append(raw, sizeof(T));
                }
                else
                {
                    fields(*this, value);
                }
            }

            template <class T, std::size_t N>
            void operator()(std::array<T, N>& values)
            {
                for (T& value : values)
                {
                    (*this)(value);
                }
            }

            template <class T, std::size_t N>
            void operator()(T (&values)[N])
            {
                for (T& value : values)
                {
                    (*this)(value);
                }
            }
        };

        struct Reader
        {
            char const* data;
            std::size_t size;
            std::size_t offset = 0;
            bool ok = true;

            template <class T>
            void operator()(T& value)
            {
                if constexpr (std::is_arithmetic_v<T> || std::is_enum_v<T>)
                {
                    if (offset + sizeof(T) > size)
                    {
                        ok = false;
                        return;
                    }
                    std::memcpy(&value, data + offset, sizeof(T));
                    offset += sizeof(T);
                }
                else
                {
                    fields(*this, value);
                }
            }

            template <class T, std::size_t N>
            void operator()(std::array<T, N>& values)
            {
                for (T& value : values)
                {
                    (*this)(value);
                }
            }

            template <class T, std::size_t N>
            void operator()(T (&values)[N])
            {
                for (T& value : values)
                {
                    (*this)(value);
                }
            }
        };

        template <class A>
        void fields(A& a, Vec2& v)
        {
            a(v.x);
            a(v.y);
        }

        template <class A>
        void fields(A& a, Bone& bone)
        {
            a(bone.name);
            a(bone.length);
            a(bone.axis);
            a(bone.mass);
            a(bone.comFraction);
            a(bone.comOffset);
            a(bone.inertia);
        }

        template <class A>
        void fields(A& a, Joint& joint)
        {
            a(joint.name);
            a(joint.parent);
            a(joint.attach);
            a(joint.restAngle);
            a(joint.minAngle);
            a(joint.maxAngle);
            a(joint.strength);
            a(joint.kp);
            a(joint.kd);
            a(joint.damping);
            a(joint.stiffness);
        }

        template <class A>
        void fields(A& a, BodyPoint& point)
        {
            a(point.body);
            a(point.local);
        }

        template <class A>
        void fields(A& a, ContactParams& params)
        {
            a(params.kn);
            a(params.cn);
            a(params.mu);
            a(params.slipVelocity);
        }

        template <class A>
        void fields(A& a, LimitParams& params)
        {
            a(params.stiffness);
            a(params.damping);
        }

        template <class A>
        void fields(A& a, Model& model)
        {
            a(model.root);
            a(model.pinPoint);
            a(model.bodyCount);
            a(model.jointCount);
            a(model.bones);
            a(model.joints);
            a(model.contactCount);
            a(model.contacts);
            a(model.probeCount);
            a(model.fallProbes);
            a(model.head);
            a(model.contact);
            a(model.limits);
            a(model.gravity);
        }

        template <class A>
        void fields(A& a, Box& box)
        {
            a(box.min);
            a(box.max);
        }

        template <class A>
        void fields(A& a, Terrain& terrain)
        {
            a(terrain.floorHeight);
            a(terrain.boxCount);
            a(terrain.boxes);
        }

        template <class A>
        void fields(A& a, Goal& goal)
        {
            a(goal.standHeight);
            a(goal.stepFoot);
            a(goal.footGoalX);
            a(goal.footGoalTime);
            a(goal.closeFoot);
            a(goal.closeGoalX);
            a(goal.closeStartTime);
            a(goal.closeGoalTime);
            a(goal.settleTime);
        }

        template <class A>
        void fields(A& a, CostWeights& weights)
        {
            a(weights.comHeight);
            a(weights.upright);
            a(weights.headSteady);
            a(weights.comOverSupport);
            a(weights.comVelocity);
            a(weights.effort);
            a(weights.smoothness);
            a(weights.slip);
            a(weights.restPose);
            a(weights.footGoal);
            a(weights.closeGoal);
            a(weights.stanceFlat);
            a(weights.stanceMotion);
            a(weights.torqueRate);
            a(weights.fall);
            a(weights.settle);
            a(weights.goalLinear);
            a(weights.stabilityMargin);
            a(weights.contactMargin);
        }

        template <class A>
        void fields(A& a, State& state)
        {
            a(state.time);
            a(state.q);
            a(state.v);
        }

        template <class A>
        void fields(A& a, Controls& controls)
        {
            a(controls.target);
        }

        template <class A>
        void fields(A& a, ControlSpline& spline)
        {
            a(spline.t0);
            a(spline.spacing);
            a(spline.knotCount);
            a(spline.knots);
        }

        template <class A>
        void fields(A& a, CostTerms& terms)
        {
            a(terms.value);
            a(terms.total);
        }

        template <class A>
        void fields(A& a, ModelRecord& record)
        {
            a(record.model);
            a(record.terrain);
        }

        template <class A>
        void fields(A& a, Push& push)
        {
            a(push.body);
            a(push.force);
            a(push.startTime);
            a(push.duration);
        }

        template <class A>
        void fields(A& a, MotorNoise& noise)
        {
            a(noise.scale);
            a(noise.floorTorque);
            a(noise.timeConstant);
        }

        template <class A>
        void fields(A& a, Conditions& conditions)
        {
            a(conditions.hasPush);
            a(conditions.push);
            a(conditions.reactionDelay);
            a(conditions.motorNoise);
            a(conditions.noiseSeed);
            a(conditions.robustSamples);
            a(conditions.robustMode);
        }

        template <class A>
        void fields(A& a, GoalRecord& record)
        {
            a(record.goal);
            a(record.weights);
            a(record.conditions);
        }

        template <class A>
        void fields(A& a, RolloutRecord& record)
        {
            a(record.modelId);
            a(record.goalId);
            a(record.window);
            a(record.iteration);
            a(record.sample);
            a(record.flags);
            a(record.start);
            a(record.spline);
            a(record.dt);
            a(record.steps);
            a(record.stepsRun);
            a(record.cost);
            a(record.end);
        }

        template <class A>
        void fields(A& a, RolloutLogHeader& header)
        {
            a(header.version);
            a(header.byteOrder);
            a(header.maxBodies);
            a(header.maxJoints);
            a(header.maxDof);
            a(header.maxContacts);
            a(header.maxProbes);
            a(header.maxKnots);
            a(header.maxBoxes);
            a(header.termCount);
            a(header.modelRecordSize);
            a(header.goalRecordSize);
            a(header.rolloutRecordSize);
        }

        template <class T>
        uint32_t encodedSize()
        {
            std::string bytes;
            Writer writer{ bytes };
            T value{};
            writer(value);
            return uint32_t(bytes.size());
        }

        template <class T>
        bool decode(std::string const& bytes, T& out)
        {
            Reader reader{ bytes.data(), bytes.size() };
            reader(out);
            return reader.ok && reader.offset == bytes.size();
        }

        bool sameHeader(RolloutLogHeader const& a, RolloutLogHeader const& b)
        {
            return a.version == b.version && a.byteOrder == b.byteOrder
                && a.maxBodies == b.maxBodies && a.maxJoints == b.maxJoints
                && a.maxDof == b.maxDof && a.maxContacts == b.maxContacts
                && a.maxProbes == b.maxProbes && a.maxKnots == b.maxKnots
                && a.maxBoxes == b.maxBoxes && a.termCount == b.termCount
                && a.modelRecordSize == b.modelRecordSize
                && a.goalRecordSize == b.goalRecordSize
                && a.rolloutRecordSize == b.rolloutRecordSize;
        }
    } // namespace

    RolloutLogHeader currentRolloutLogHeader()
    {
        RolloutLogHeader header;
        header.version = kVersion;
        header.byteOrder = kByteOrder;
        header.maxBodies = kMaxBodies;
        header.maxJoints = kMaxJoints;
        header.maxDof = kMaxDof;
        header.maxContacts = kMaxContacts;
        header.maxProbes = kMaxProbes;
        header.maxKnots = kMaxKnots;
        header.maxBoxes = kMaxBoxes;
        header.termCount = uint32_t(kTermCount);
        header.modelRecordSize = encodedSize<ModelRecord>();
        header.goalRecordSize = encodedSize<GoalRecord>();
        header.rolloutRecordSize = encodedSize<RolloutRecord>();
        return header;
    }

    RolloutLog::RolloutLog(std::string const& path) :
        file_(path, std::ios::binary)
    {
        RolloutLogHeader header = currentRolloutLogHeader();
        buffer_.assign(kMagic, sizeof(kMagic));
        Writer writer{ buffer_ };
        writer(header);
        file_.write(buffer_.data(), std::streamsize(buffer_.size()));
    }

    bool RolloutLog::isOpen() const
    {
        return file_.is_open() && file_.good();
    }

    void RolloutLog::writeRecord(uint32_t tag)
    {
        uint32_t const size = uint32_t(buffer_.size());
        file_.write(reinterpret_cast<char const*>(&tag), sizeof(tag));
        file_.write(reinterpret_cast<char const*>(&size), sizeof(size));
        file_.write(buffer_.data(), std::streamsize(buffer_.size()));
    }

    uint32_t RolloutLog::writeModel(Model const& model, Terrain const& terrain)
    {
        ModelRecord record = { model, terrain };
        buffer_.clear();
        Writer writer{ buffer_ };
        writer(record);
        writeRecord(kModelTag);
        return modelCount_++;
    }

    uint32_t RolloutLog::writeGoal(Goal const& goal,
        CostWeights const& weights,
        Conditions const& conditions)
    {
        GoalRecord record = { goal, weights, conditions };
        buffer_.clear();
        Writer writer{ buffer_ };
        writer(record);
        writeRecord(kGoalTag);
        return goalCount_++;
    }

    void RolloutLog::writeRollout(RolloutRecord const& record)
    {
        RolloutRecord copy = record;
        buffer_.clear();
        Writer writer{ buffer_ };
        writer(copy);
        writeRecord(kRolloutTag);
    }

    bool readRolloutLog(std::string const& path, RolloutLogContents& contents)
    {
        std::ifstream in(path, std::ios::binary);
        RolloutLogHeader const expected = currentRolloutLogHeader();
        std::size_t const headerSize =
            sizeof(kMagic) + encodedSize<RolloutLogHeader>();
        std::string bytes(headerSize, '\0');
        if (!in.read(bytes.data(), std::streamsize(bytes.size()))
            || !std::equal(kMagic, kMagic + 4, bytes.data()))
        {
            return false;
        }
        Reader headerReader{ bytes.data() + sizeof(kMagic),
            bytes.size() - sizeof(kMagic) };
        headerReader(contents.header);
        if (!sameHeader(contents.header, expected))
        {
            return false;
        }

        uint32_t tagAndSize[2];
        while (in.read(reinterpret_cast<char*>(tagAndSize), sizeof(tagAndSize)))
        {
            uint32_t const tag = tagAndSize[0];
            uint32_t const size = tagAndSize[1];
            bytes.resize(size);
            if (!in.read(bytes.data(), std::streamsize(size)))
            {
                return false;
            }

            bool ok = true;
            if (tag == kModelTag)
            {
                ModelRecord record{};
                ok = decode(bytes, record);
                if (ok)
                {
                    contents.models.push_back(record);
                }
            }
            else if (tag == kGoalTag)
            {
                GoalRecord record{};
                ok = decode(bytes, record);
                if (ok)
                {
                    contents.goals.push_back(record);
                }
            }
            else if (tag == kRolloutTag)
            {
                RolloutRecord record{};
                ok = decode(bytes, record);
                if (ok)
                {
                    contents.rollouts.push_back(record);
                }
            }
            if (!ok)
            {
                return false;
            }
        }
        return in.eof() && in.gcount() == 0;
    }
} // namespace synthanim
