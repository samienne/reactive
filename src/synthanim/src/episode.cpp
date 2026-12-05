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
                for (float value : values)
                {
                    f32(value);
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
                if (std::size_t(size) * 4 > bytes_.size() - offset_)
                {
                    ok_ = false;
                    return values;
                }
                values.resize(size);
                for (float& value : values)
                {
                    value = f32();
                }
                return values;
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

    bool writeEpisode(std::string const& path, Episode const& episode)
    {
        uint32_t const size = rowSize(episode.dofs, episode.contacts);
        Writer body;
        body.u32(kEpisodeVersion);
        body.u32(episode.dofs);
        body.u32(episode.contacts);
        body.u32(uint32_t(episode.states.size() / size));
        body.u32(uint32_t(episode.windows.size()));
        body.u32(uint32_t(episode.rollouts.size()));
        body.u32(size);
        writeConfig(body, episode.config);
        body.u32(episode.labels.recovered);
        body.u32(episode.labels.fell);
        body.f32(episode.labels.fallTime);
        body.f32(episode.labels.minMargin);
        body.f32(episode.labels.finalPitch);
        body.row(episode.states);
        for (EpisodeWindow const& window : episode.windows)
        {
            body.u32(window.step);
            body.row(window.row);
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
        if (in.u32() != kEpisodeVersion)
        {
            return false;
        }
        Episode result;
        result.dofs = in.u32();
        result.contacts = in.u32();
        uint32_t const stateCount = in.u32();
        uint32_t const windowCount = in.u32();
        uint32_t const rolloutCount = in.u32();
        uint32_t const size = in.u32();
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
        result.states = in.row(uint32_t(std::size_t(stateCount) * size));
        for (uint32_t w = 0; w < windowCount && in.ok(); ++w)
        {
            EpisodeWindow window;
            window.step = in.u32();
            window.row = in.row(size);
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
