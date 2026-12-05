#include <synthanim/cost.h>
#include <synthanim/episode.h>
#include <synthanim/stability.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <utility>

namespace synthanim
{
    namespace
    {
        constexpr char kMagic[4] = { 'S', 'A', 'E', 'P' };
        constexpr std::size_t kBodyCountIndex = 6;
        constexpr std::size_t kJointCountIndex = 7;
        constexpr std::size_t kParameterLead = 8;
        constexpr std::size_t kParametersPerBody = 2;
        constexpr std::size_t kParametersPerJoint = 6;
        constexpr uint32_t kNoiseSeedParameterVersion = 2;
        constexpr int kNoiseSeedPieces = 4;
        constexpr int kNoiseSeedPieceBits = 16;

        bool isCount(float value)
        {
            return std::isfinite(value) && value >= 0.0f
                && value == std::floor(value);
        }

        class Writer
        {
        public:
            void u16(uint16_t value)
            {
                bytes_.push_back(char(value & 0xFF));
                bytes_.push_back(char(value >> 8));
            }

            void u32(uint32_t value)
            {
                for (int i = 0; i < 4; ++i)
                {
                    bytes_.push_back(char((value >> (8 * i)) & 0xFF));
                }
            }

            void u64(uint64_t value)
            {
                u32(uint32_t(value));
                u32(uint32_t(value >> 32));
            }

            void f32(float value)
            {
                uint32_t bits;
                std::memcpy(&bits, &value, sizeof bits);
                u32(bits);
            }

            void row(std::vector<float> const& values)
            {
                span(values.data(), values.size());
            }

            void span(float const* values, std::size_t count)
            {
                for (std::size_t i = 0; i < count; ++i)
                {
                    f32(values[i]);
                }
            }

            std::vector<char> const& bytes() const
            {
                return bytes_;
            }

        private:
            std::vector<char> bytes_;
        };

        class Reader
        {
        public:
            explicit Reader(std::vector<char> bytes) : bytes_(std::move(bytes))
            {
            }

            bool ok() const
            {
                return ok_;
            }

            bool atEnd() const
            {
                return offset_ == bytes_.size();
            }

            uint8_t byte()
            {
                if (offset_ >= bytes_.size())
                {
                    ok_ = false;
                    return 0;
                }
                return uint8_t(bytes_[offset_++]);
            }

            uint16_t u16()
            {
                uint16_t const lo = byte();
                return uint16_t(lo | (uint16_t(byte()) << 8));
            }

            uint32_t u32()
            {
                uint32_t value = 0;
                for (int i = 0; i < 4; ++i)
                {
                    value |= uint32_t(byte()) << (8 * i);
                }
                return value;
            }

            uint64_t u64()
            {
                uint64_t const lo = u32();
                return lo | (uint64_t(u32()) << 32);
            }

            float f32()
            {
                uint32_t const bits = u32();
                float value;
                std::memcpy(&value, &bits, sizeof value);
                return value;
            }

            std::vector<float> row(uint32_t size)
            {
                std::vector<float> values;
                append(values, size);
                return values;
            }

            void append(std::vector<float>& values, uint32_t size)
            {
                if (!ok_ || std::size_t(size) * 4 > bytes_.size() - offset_)
                {
                    ok_ = false;
                    return;
                }
                for (uint32_t i = 0; i < size; ++i)
                {
                    values.push_back(f32());
                }
            }

        private:
            std::vector<char> bytes_;
            std::size_t offset_ = 0;
            bool ok_ = true;
        };

        void writeConfig(Writer& out, EpisodeConfig const& config)
        {
            out.u64(config.seed);
            out.f32(config.effort);
            out.u32(config.hasPush);
            out.f32(config.pushTime);
            out.f32(config.pushDuration);
            out.f32(config.pushForce);
            out.u32(uint32_t(config.pushBody));
            out.f32(config.reactionDelay);
            out.f32(config.motorNoise);
            out.u32(config.samples);
            out.u32(config.iterations);
            out.u32(config.robust);
            out.f32(config.duration);
            out.f32(config.stateInterval);
            out.u32(config.logVersion);
        }

        EpisodeConfig readConfig(Reader& in)
        {
            EpisodeConfig config;
            config.seed = in.u64();
            config.effort = in.f32();
            config.hasPush = in.u32();
            config.pushTime = in.f32();
            config.pushDuration = in.f32();
            config.pushForce = in.f32();
            config.pushBody = int32_t(in.u32());
            config.reactionDelay = in.f32();
            config.motorNoise = in.f32();
            config.samples = in.u32();
            config.iterations = in.u32();
            config.robust = in.u32();
            config.duration = in.f32();
            config.stateInterval = in.f32();
            config.logVersion = in.u32();
            return config;
        }
    } // namespace

    uint32_t rowSize(uint32_t dofs, uint32_t contacts)
    {
        return 1 + 2 * dofs + 2 * contacts + 1;
    }

    uint32_t goalRowSize(uint32_t feet)
    {
        return 2 + 3 * feet;
    }

    uint32_t driveRowSize(uint32_t actuated)
    {
        return actuated + 1;
    }

    uint32_t actuatedCount(Model const& model)
    {
        uint32_t count = 0;
        for (int j = 0; j < model.jointCount; ++j)
        {
            if (isActuated(model.joints[std::size_t(j)]))
            {
                ++count;
            }
        }
        return count;
    }

    std::vector<float> episodeGoalRow(Model const& model,
        Goal const& goal,
        State const& state)
    {
        int const feet = footCount(model);
        double const rootX =
            model.root == RootType::Floating ? state.q[0] : model.pinPoint.x;
        std::vector<float> row;
        row.reserve(goalRowSize(uint32_t(feet)));
        row.push_back(float(goal.standHeight));
        row.push_back(float(swingFoot(goal, state.time)));
        for (int f = 0; f < feet; ++f)
        {
            if (f == goal.stepFoot)
            {
                row.push_back(1.0f);
                row.push_back(float(goal.footGoalX - rootX));
                row.push_back(float(goal.footGoalTime - state.time));
            }
            else if (f == goal.closeFoot)
            {
                row.push_back(1.0f);
                row.push_back(float(goal.closeGoalX - rootX));
                row.push_back(float(goal.closeGoalTime - state.time));
            }
            else
            {
                row.insert(row.end(), 3, 0.0f);
            }
        }
        return row;
    }

    std::vector<float> episodeDriveRow(Model const& model,
        Controls const& controls,
        float stiffnessScale)
    {
        std::vector<float> row;
        row.reserve(driveRowSize(actuatedCount(model)));
        for (int j = 0; j < model.jointCount; ++j)
        {
            if (isActuated(model.joints[std::size_t(j)]))
            {
                row.push_back(float(controls.target[std::size_t(j)]));
            }
        }
        row.push_back(stiffnessScale);
        return row;
    }

    std::vector<float> episodeParameters(Model const& model,
        double height,
        double effort,
        uint64_t noiseSeed)
    {
        EffortTone const tone = effortTone(effort);
        std::vector<float> block{ float(height),
            float(totalMass(model)),
            float(model.gravity),
            float(effort),
            float(tone.kpScale),
            float(tone.kdScale),
            float(model.bodyCount),
            float(model.jointCount) };
        for (int b = 0; b < model.bodyCount; ++b)
        {
            block.push_back(float(model.bones[std::size_t(b)].length));
        }
        for (int b = 0; b < model.bodyCount; ++b)
        {
            block.push_back(float(model.bones[std::size_t(b)].mass));
        }
        for (int j = 0; j < model.jointCount; ++j)
        {
            Joint const& joint = model.joints[std::size_t(j)];
            block.insert(block.end(),
                { float(joint.strength),
                    float(joint.kp),
                    float(joint.kd),
                    float(joint.restAngle),
                    float(joint.minAngle),
                    float(joint.maxAngle) });
        }
        for (int piece = 0; piece < kNoiseSeedPieces; ++piece)
        {
            block.push_back(float(
                (noiseSeed >> (kNoiseSeedPieceBits * piece)) & 0xFFFFu));
        }
        return block;
    }

    std::optional<uint64_t> episodeNoiseSeed(uint32_t parameterVersion,
        std::vector<float> const& parameters)
    {
        if (parameterVersion < kNoiseSeedParameterVersion
            || parameters.size() < kParameterLead
            || !isCount(parameters[kBodyCountIndex])
            || !isCount(parameters[kJointCountIndex]))
        {
            return std::nullopt;
        }
        double const bodies = parameters[kBodyCountIndex];
        double const joints = parameters[kJointCountIndex];
        double const at = kParameterLead + kParametersPerBody * bodies
            + kParametersPerJoint * joints;
        if (at + kNoiseSeedPieces > double(parameters.size()))
        {
            return std::nullopt;
        }
        uint64_t seed = 0;
        for (int piece = 0; piece < kNoiseSeedPieces; ++piece)
        {
            float const value = parameters[std::size_t(at) + std::size_t(piece)];
            if (!isCount(value) || value > 0xFFFFu)
            {
                return std::nullopt;
            }
            seed |= uint64_t(value) << (kNoiseSeedPieceBits * piece);
        }
        return seed;
    }

    std::vector<float> episodeRow(Model const& model,
        Terrain const& terrain,
        std::vector<State> const& states,
        std::vector<Controls> const& controls,
        Push const* push,
        std::size_t i)
    {
        State const& state = states[i];
        int const dofs = dofCount(model);
        std::vector<float> row;
        row.reserve(rowSize(uint32_t(dofs), uint32_t(model.contactCount)));
        row.push_back(float(state.time));
        for (int k = 0; k < dofs; ++k)
        {
            row.push_back(float(state.q[std::size_t(k)]));
        }
        for (int k = 0; k < dofs; ++k)
        {
            row.push_back(float(state.v[std::size_t(k)]));
        }

        Controls const drive = controls.empty()
            ? restControls(model)
            : controls[std::min(i, controls.size() - 1)];
        StepInfo info{};
        step(model, terrain, state, drive, 0.001, &info, push);
        for (int c = 0; c < model.contactCount; ++c)
        {
            row.push_back(info.contacts[std::size_t(c)].active ? 1.0f : 0.0f);
        }
        for (int c = 0; c < model.contactCount; ++c)
        {
            row.push_back(float(info.contacts[std::size_t(c)].normalForce));
        }

        Kinematics const kin = computeKinematics(model, state);
        Support const support = supportOf(model, terrain, kin, 1e-3);
        row.push_back(support.empty
                ? std::numeric_limits<float>::quiet_NaN()
                : float(stabilityMargin(model, kin, support)));
        return row;
    }

    EpisodeLabels episodeLabels(Model const& model,
        Terrain const& terrain,
        std::vector<State> const& states)
    {
        EpisodeLabels labels;
        for (State const& state : states)
        {
            if (hasFallen(model, terrain, state))
            {
                labels.fell = 1;
                labels.fallTime = float(state.time);
                break;
            }
        }
        labels.recovered = hasRecovered(model, terrain, states) ? 1 : 0;
        labels.minMargin = float(
            std::min(1e9, minStabilityMargin(model, terrain, states, 0.0)));
        int const pitch = model.root == RootType::Floating ? 2 : 0;
        labels.finalPitch =
            states.empty() ? 0.0f : float(states.back().q[std::size_t(pitch)]);
        return labels;
    }

    std::vector<State> episodeStates(Episode const& episode)
    {
        std::vector<State> states;
        uint32_t const size = rowSize(episode.dofs, episode.contacts);
        if (episode.dofs > uint32_t(kMaxDof)
            || episode.states.size() % size != 0)
        {
            return states;
        }
        for (std::size_t at = 0; at < episode.states.size(); at += size)
        {
            float const* row = episode.states.data() + at;
            State state{};
            state.time = row[0];
            for (uint32_t i = 0; i < episode.dofs; ++i)
            {
                state.q[i] = row[1 + i];
                state.v[i] = row[1 + episode.dofs + i];
            }
            states.push_back(state);
        }
        return states;
    }

    bool writeEpisode(std::string const& path, Episode const& episode)
    {
        bool const extended = episode.version >= 2;
        uint32_t const size = rowSize(episode.dofs, episode.contacts);
        uint32_t const goalSize = extended ? goalRowSize(episode.feet) : 0;
        uint32_t const driveSize =
            extended ? driveRowSize(episode.actuated) : 0;
        std::size_t const count = episode.states.size() / size;
        if (episode.version < 1 || episode.version > kEpisodeVersion
            || episode.states.size() != count * size
            || episode.goals.size() != count * goalSize
            || episode.drives.size() != count * driveSize)
        {
            return false;
        }
        Writer body;
        body.u32(episode.version);
        body.u32(episode.dofs);
        body.u32(episode.contacts);
        body.u32(uint32_t(count));
        body.u32(uint32_t(episode.windows.size()));
        body.u32(uint32_t(episode.rollouts.size()));
        body.u32(size);
        if (extended)
        {
            body.u32(episode.feet);
            body.u32(episode.actuated);
            body.u32(goalSize);
            body.u32(driveSize);
        }
        writeConfig(body, episode.config);
        body.u32(episode.labels.recovered);
        body.u32(episode.labels.fell);
        body.f32(episode.labels.fallTime);
        body.f32(episode.labels.minMargin);
        body.f32(episode.labels.finalPitch);
        if (extended)
        {
            body.u32(episode.parameterVersion);
            body.u32(uint32_t(episode.parameters.size()));
            body.row(episode.parameters);
        }
        for (std::size_t i = 0; i < count; ++i)
        {
            body.span(episode.states.data() + i * size, size);
            body.span(episode.goals.data() + i * goalSize, goalSize);
            body.span(episode.drives.data() + i * driveSize, driveSize);
        }
        for (EpisodeWindow const& window : episode.windows)
        {
            if (window.row.size() != size || window.goal.size() != goalSize
                || window.drive.size() != driveSize)
            {
                return false;
            }
            body.u32(window.step);
            body.row(window.row);
            body.row(window.goal);
            body.row(window.drive);
        }
        for (EpisodeRollout const& rollout : episode.rollouts)
        {
            body.u32(rollout.window);
            body.u16(rollout.iteration);
            body.u16(rollout.sample);
            body.u32(rollout.flags);
            body.u32(rollout.stepsRun);
            body.f32(rollout.cost);
            body.f32(rollout.minMargin);
        }

        std::ofstream file(path, std::ios::binary);
        file.write(kMagic, sizeof kMagic);
        file.write(body.bytes().data(), std::streamsize(body.bytes().size()));
        return bool(file);
    }

    bool readEpisode(std::string const& path, Episode& episode)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file)
        {
            return false;
        }
        std::vector<char> bytes((std::istreambuf_iterator<char>(file)),
            std::istreambuf_iterator<char>());
        if (bytes.size() < sizeof kMagic
            || std::memcmp(bytes.data(), kMagic, sizeof kMagic) != 0)
        {
            return false;
        }
        bytes.erase(bytes.begin(), bytes.begin() + sizeof kMagic);
        Reader in(std::move(bytes));
        Episode result;
        result.version = in.u32();
        if (result.version < 1 || result.version > kEpisodeVersion)
        {
            return false;
        }
        bool const extended = result.version >= 2;
        result.dofs = in.u32();
        result.contacts = in.u32();
        uint32_t const stateCount = in.u32();
        uint32_t const windowCount = in.u32();
        uint32_t const rolloutCount = in.u32();
        uint32_t const size = in.u32();
        uint32_t goalSize = 0;
        uint32_t driveSize = 0;
        if (extended)
        {
            result.feet = in.u32();
            result.actuated = in.u32();
            goalSize = in.u32();
            driveSize = in.u32();
            if (goalSize != goalRowSize(result.feet)
                || driveSize != driveRowSize(result.actuated))
            {
                return false;
            }
        }
        if (!in.ok() || size != rowSize(result.dofs, result.contacts))
        {
            return false;
        }
        result.config = readConfig(in);
        result.labels.recovered = in.u32();
        result.labels.fell = in.u32();
        result.labels.fallTime = in.f32();
        result.labels.minMargin = in.f32();
        result.labels.finalPitch = in.f32();
        if (extended)
        {
            result.parameterVersion = in.u32();
            result.parameters = in.row(in.u32());
        }
        for (uint32_t i = 0; i < stateCount && in.ok(); ++i)
        {
            in.append(result.states, size);
            if (extended)
            {
                in.append(result.goals, goalSize);
                in.append(result.drives, driveSize);
            }
        }
        for (uint32_t w = 0; w < windowCount && in.ok(); ++w)
        {
            EpisodeWindow window;
            window.step = in.u32();
            window.row = in.row(size);
            if (extended)
            {
                window.goal = in.row(goalSize);
                window.drive = in.row(driveSize);
            }
            result.windows.push_back(std::move(window));
        }
        for (uint32_t r = 0; r < rolloutCount && in.ok(); ++r)
        {
            EpisodeRollout rollout;
            rollout.window = in.u32();
            rollout.iteration = in.u16();
            rollout.sample = in.u16();
            rollout.flags = in.u32();
            rollout.stepsRun = in.u32();
            rollout.cost = in.f32();
            rollout.minMargin = in.f32();
            result.rollouts.push_back(rollout);
        }
        if (!in.ok() || !in.atEnd())
        {
            return false;
        }
        episode = std::move(result);
        return true;
    }
} // namespace synthanim
