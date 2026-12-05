#include "testmodels.h"

#include <gtest/gtest.h>
#include <synthanim/episode.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

using namespace synthanim;

namespace
{
    Episode sampleEpisode()
    {
        Episode episode;
        episode.dofs = 3;
        episode.contacts = 2;
        episode.feet = 2;
        episode.actuated = 2;
        episode.parameterVersion = kEpisodeParameterVersion;
        episode.parameters = { 1.75f, 75.0f, 9.81f, 0.25f };
        episode.config.seed = 0x0123456789ABCDEFull;
        episode.config.effort = 0.25f;
        episode.config.hasPush = 1;
        episode.config.pushTime = 1.0f;
        episode.config.pushDuration = 0.1f;
        episode.config.pushForce = -210.0f;
        episode.config.pushBody = 1;
        episode.config.reactionDelay = 0.1f;
        episode.config.motorNoise = 0.1f;
        episode.config.samples = 128;
        episode.config.iterations = 16;
        episode.config.robust = 1;
        episode.config.duration = 3.0f;
        episode.config.stateInterval = 0.01f;
        episode.config.logVersion = 8;
        episode.labels = { 0, 1, 1.25f, -0.5f, 1.5f };
        uint32_t const size = rowSize(3, 2);
        for (uint32_t i = 0; i < 2 * size; ++i)
        {
            episode.states.push_back(float(i) * 0.5f);
        }
        episode.states.back() = std::nanf("");
        for (uint32_t i = 0; i < 2 * goalRowSize(2); ++i)
        {
            episode.goals.push_back(float(i) - 3.0f);
        }
        for (uint32_t i = 0; i < 2 * driveRowSize(2); ++i)
        {
            episode.drives.push_back(float(i) * 0.25f);
        }
        EpisodeWindow window;
        window.step = 100;
        window.row.assign(size, -2.0f);
        window.goal.assign(goalRowSize(2), 4.0f);
        window.drive.assign(driveRowSize(2), 0.5f);
        episode.windows.push_back(window);
        episode.rollouts.push_back({ 0, 3, 7, 1, 250, 12.5f, -0.25f });
        episode.rollouts.push_back({ 0, 15, 128, 0, 900, 3.0f, 0.05f });
        return episode;
    }

    std::string tempPath(char const* name)
    {
        return std::string(::testing::TempDir()) + name;
    }

    class Bytes
    {
    public:
        void u32(uint32_t value)
        {
            for (int i = 0; i < 4; ++i)
            {
                bytes_.push_back(char((value >> (8 * i)) & 0xFF));
            }
        }

        void f32(float value)
        {
            uint32_t bits;
            std::memcpy(&bits, &value, sizeof bits);
            u32(bits);
        }

        bool save(std::string const& path) const
        {
            std::ofstream out(path, std::ios::binary);
            out.write(bytes_.data(), std::streamsize(bytes_.size()));
            return bool(out);
        }

    private:
        std::vector<char> bytes_;
    };

    /**
     * @brief A version 1 file: one dof, one contact, one state, one
     * window and one rollout.
     */
    Bytes versionOneEpisode()
    {
        Bytes file;
        file.u32(0x50454153);
        for (uint32_t value : { 1u, 1u, 1u, 1u, 1u, 1u, rowSize(1, 1) })
        {
            file.u32(value);
        }
        file.u32(7);
        file.u32(0);
        file.f32(0.5f);
        for (int i = 0; i < 13; ++i)
        {
            file.u32(0);
        }
        file.u32(1);
        file.u32(0);
        file.f32(-1.0f);
        file.f32(0.125f);
        file.f32(0.0f);
        for (float value : { 0.0f, 1.0f, 2.0f, 1.0f, 700.0f, 0.05f })
        {
            file.f32(value);
        }
        file.u32(100);
        for (int i = 0; i < 6; ++i)
        {
            file.f32(-2.0f);
        }
        file.u32(0);
        file.u32((7u << 16) | 3u);
        file.u32(1);
        file.u32(250);
        file.f32(12.5f);
        file.f32(-0.25f);
        return file;
    }
} // namespace

TEST(EpisodeTest, RoundTripsEveryField)
{
    Episode const written = sampleEpisode();
    std::string const path = tempPath("episode_roundtrip.saep");
    ASSERT_TRUE(writeEpisode(path, written));

    Episode read;
    ASSERT_TRUE(readEpisode(path, read));
    std::remove(path.c_str());

    EXPECT_EQ(kEpisodeVersion, read.version);
    EXPECT_EQ(written.dofs, read.dofs);
    EXPECT_EQ(written.contacts, read.contacts);
    EXPECT_EQ(written.feet, read.feet);
    EXPECT_EQ(written.actuated, read.actuated);
    EXPECT_EQ(written.parameterVersion, read.parameterVersion);
    EXPECT_EQ(written.parameters, read.parameters);
    EXPECT_EQ(written.config.seed, read.config.seed);
    EXPECT_EQ(written.config.effort, read.config.effort);
    EXPECT_EQ(written.config.hasPush, read.config.hasPush);
    EXPECT_EQ(written.config.pushTime, read.config.pushTime);
    EXPECT_EQ(written.config.pushDuration, read.config.pushDuration);
    EXPECT_EQ(written.config.pushForce, read.config.pushForce);
    EXPECT_EQ(written.config.pushBody, read.config.pushBody);
    EXPECT_EQ(written.config.reactionDelay, read.config.reactionDelay);
    EXPECT_EQ(written.config.motorNoise, read.config.motorNoise);
    EXPECT_EQ(written.config.samples, read.config.samples);
    EXPECT_EQ(written.config.iterations, read.config.iterations);
    EXPECT_EQ(written.config.robust, read.config.robust);
    EXPECT_EQ(written.config.duration, read.config.duration);
    EXPECT_EQ(written.config.stateInterval, read.config.stateInterval);
    EXPECT_EQ(written.config.logVersion, read.config.logVersion);
    EXPECT_EQ(written.labels.recovered, read.labels.recovered);
    EXPECT_EQ(written.labels.fell, read.labels.fell);
    EXPECT_EQ(written.labels.fallTime, read.labels.fallTime);
    EXPECT_EQ(written.labels.minMargin, read.labels.minMargin);
    EXPECT_EQ(written.labels.finalPitch, read.labels.finalPitch);

    ASSERT_EQ(written.states.size(), read.states.size());
    for (std::size_t i = 0; i + 1 < written.states.size(); ++i)
    {
        EXPECT_EQ(written.states[i], read.states[i]);
    }
    EXPECT_TRUE(std::isnan(read.states.back()));
    EXPECT_EQ(written.goals, read.goals);
    EXPECT_EQ(written.drives, read.drives);

    ASSERT_EQ(1u, read.windows.size());
    EXPECT_EQ(100u, read.windows[0].step);
    EXPECT_EQ(written.windows[0].row, read.windows[0].row);
    EXPECT_EQ(written.windows[0].goal, read.windows[0].goal);
    EXPECT_EQ(written.windows[0].drive, read.windows[0].drive);

    ASSERT_EQ(2u, read.rollouts.size());
    for (std::size_t r = 0; r < 2; ++r)
    {
        EpisodeRollout const& a = written.rollouts[r];
        EpisodeRollout const& b = read.rollouts[r];
        EXPECT_EQ(a.window, b.window);
        EXPECT_EQ(a.iteration, b.iteration);
        EXPECT_EQ(a.sample, b.sample);
        EXPECT_EQ(a.flags, b.flags);
        EXPECT_EQ(a.stepsRun, b.stepsRun);
        EXPECT_EQ(a.cost, b.cost);
        EXPECT_EQ(a.minMargin, b.minMargin);
    }
}

TEST(EpisodeTest, StartsWithMagicAndLittleEndianVersion)
{
    std::string const path = tempPath("episode_header.saep");
    ASSERT_TRUE(writeEpisode(path, sampleEpisode()));
    std::ifstream file(path, std::ios::binary);
    char bytes[8] = {};
    file.read(bytes, sizeof bytes);
    file.close();
    std::remove(path.c_str());

    EXPECT_EQ(std::string("SAEP"), std::string(bytes, 4));
    EXPECT_EQ(char(kEpisodeVersion), bytes[4]);
    EXPECT_EQ(0, bytes[5]);
    EXPECT_EQ(0, bytes[6]);
    EXPECT_EQ(0, bytes[7]);
}

TEST(EpisodeTest, ReadsVersionOneFile)
{
    std::string const path = tempPath("episode_v1.saep");
    ASSERT_TRUE(versionOneEpisode().save(path));

    Episode read;
    ASSERT_TRUE(readEpisode(path, read));
    std::remove(path.c_str());

    EXPECT_EQ(1u, read.version);
    EXPECT_EQ(1u, read.dofs);
    EXPECT_EQ(1u, read.contacts);
    EXPECT_EQ(0u, read.feet);
    EXPECT_EQ(0u, read.actuated);
    EXPECT_EQ(7u, read.config.seed);
    EXPECT_EQ(0.5f, read.config.effort);
    EXPECT_EQ(1u, read.labels.recovered);
    EXPECT_EQ(0.125f, read.labels.minMargin);
    EXPECT_EQ(0u, read.parameterVersion);
    EXPECT_TRUE(read.parameters.empty());
    EXPECT_EQ(std::vector<float>({ 0.0f, 1.0f, 2.0f, 1.0f, 700.0f, 0.05f }),
        read.states);
    EXPECT_TRUE(read.goals.empty());
    EXPECT_TRUE(read.drives.empty());
    ASSERT_EQ(1u, read.windows.size());
    EXPECT_EQ(100u, read.windows[0].step);
    EXPECT_EQ(std::vector<float>(6, -2.0f), read.windows[0].row);
    EXPECT_TRUE(read.windows[0].goal.empty());
    ASSERT_EQ(1u, read.rollouts.size());
    EXPECT_EQ(3u, read.rollouts[0].iteration);
    EXPECT_EQ(7u, read.rollouts[0].sample);
    EXPECT_EQ(250u, read.rollouts[0].stepsRun);
    EXPECT_EQ(12.5f, read.rollouts[0].cost);
}

TEST(EpisodeTest, RejectsMismatchedGoalRows)
{
    Episode episode = sampleEpisode();
    episode.goals.pop_back();
    std::string const path = tempPath("episode_mismatch.saep");
    EXPECT_FALSE(writeEpisode(path, episode));
    std::remove(path.c_str());
}

TEST(EpisodeTest, RejectsPartialStateRows)
{
    Episode episode = sampleEpisode();
    episode.states.push_back(0.0f);
    std::string const path = tempPath("episode_partial.saep");
    EXPECT_FALSE(writeEpisode(path, episode));
    std::remove(path.c_str());
}

TEST(EpisodeTest, RejectsGoalRowsInVersionOne)
{
    Episode episode = sampleEpisode();
    episode.version = 1;
    std::string const path = tempPath("episode_version_one.saep");
    EXPECT_FALSE(writeEpisode(path, episode));
    std::remove(path.c_str());
}

TEST(EpisodeTest, RejectsUnknownVersion)
{
    Episode episode = sampleEpisode();
    episode.version = kEpisodeVersion + 1;
    std::string const path = tempPath("episode_version_next.saep");
    EXPECT_FALSE(writeEpisode(path, episode));
    std::remove(path.c_str());
}

TEST(EpisodeTest, RewritesVersionOneFileUnchanged)
{
    std::string const path = tempPath("episode_v1_in.saep");
    ASSERT_TRUE(versionOneEpisode().save(path));
    Episode read;
    ASSERT_TRUE(readEpisode(path, read));
    std::string const copy = tempPath("episode_v1_out.saep");
    ASSERT_TRUE(writeEpisode(copy, read));

    auto contents = [](std::string const& file)
    {
        std::ifstream in(file, std::ios::binary);
        return std::vector<char>(std::istreambuf_iterator<char>(in),
            std::istreambuf_iterator<char>());
    };
    std::vector<char> const original = contents(path);
    std::vector<char> const rewritten = contents(copy);
    std::remove(path.c_str());
    std::remove(copy.c_str());
    EXPECT_EQ(original, rewritten);
}

TEST(EpisodeTest, RejectsTruncatedFile)
{
    std::string const path = tempPath("episode_truncated.saep");
    ASSERT_TRUE(writeEpisode(path, sampleEpisode()));
    std::vector<char> bytes;
    {
        std::ifstream in(path, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in),
            std::istreambuf_iterator<char>());
    }
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), std::streamsize(bytes.size() - 3));
    }
    Episode read;
    EXPECT_FALSE(readEpisode(path, read));
    std::remove(path.c_str());
}

TEST(EpisodeTest, StatesComeFromTheStateRows)
{
    Episode const episode = sampleEpisode();
    std::vector<State> const states = episodeStates(episode);
    ASSERT_EQ(2u, states.size());
    uint32_t const size = rowSize(3, 2);
    EXPECT_EQ(double(episode.states[size]), states[1].time);
    EXPECT_EQ(double(episode.states[size + 1]), states[1].q[0]);
    EXPECT_EQ(double(episode.states[size + 3]), states[1].q[2]);
    EXPECT_EQ(double(episode.states[size + 4]), states[1].v[0]);
    EXPECT_EQ(double(episode.states[size + 6]), states[1].v[2]);
    EXPECT_EQ(0.0, states[1].q[3]);
}

TEST(EpisodeTest, StandingBipedIsLabelledRecovered)
{
    Model const model = makeHumanBiped(1.75, 75.0);
    Terrain const terrain = flatTerrain();
    Controls const rest = restControls(model);
    State state = restState(model, terrain);
    std::vector<State> states{ state };
    std::vector<Controls> controls;
    for (int i = 0; i < 1500; ++i)
    {
        state = step(model, terrain, state, rest, 0.001);
        states.push_back(state);
        controls.push_back(rest);
    }

    EpisodeLabels const labels = episodeLabels(model, terrain, states);
    EXPECT_EQ(1u, labels.recovered);
    EXPECT_EQ(0u, labels.fell);
    EXPECT_EQ(-1.0f, labels.fallTime);
    EXPECT_GT(labels.minMargin, 0.0f);

    std::vector<float> const row =
        episodeRow(model, terrain, states, controls, nullptr, 1000);
    uint32_t const contacts = uint32_t(model.contactCount);
    uint32_t const dofs = uint32_t(dofCount(model));
    ASSERT_EQ(rowSize(dofs, contacts), row.size());
    EXPECT_FLOAT_EQ(float(states[1000].time), row[0]);
    float weight = 0.0f;
    for (uint32_t c = 0; c < contacts; ++c)
    {
        weight += row[1 + 2 * dofs + contacts + c];
    }
    EXPECT_NEAR(75.0 * model.gravity, weight, 0.05 * 75.0 * model.gravity);
    EXPECT_GT(row.back(), 0.0f);
}

TEST(EpisodeTest, BipedGoalDriveAndParameterRows)
{
    Model const model = makeHumanBiped(1.75, 75.0);
    Terrain const terrain = flatTerrain();
    State state = restState(model, terrain);
    state.time = 0.4;
    double const rootX = state.q[0];
    Goal goal{ 0.95, 1, rootX + 0.3, 1.4 };
    goal.closeFoot = 0;
    goal.closeGoalX = rootX + 0.3;
    goal.closeStartTime = 1.7;
    goal.closeGoalTime = 2.3;

    uint32_t const feet = uint32_t(footCount(model));
    std::vector<float> const goalRow = episodeGoalRow(model, goal, state);
    ASSERT_EQ(2u, feet);
    ASSERT_EQ(goalRowSize(feet), goalRow.size());
    EXPECT_FLOAT_EQ(0.95f, goalRow[0]);
    EXPECT_EQ(1.0f, goalRow[1]);
    EXPECT_EQ(1.0f, goalRow[2]);
    EXPECT_FLOAT_EQ(0.3f, goalRow[3]);
    EXPECT_FLOAT_EQ(1.9f, goalRow[4]);
    EXPECT_EQ(1.0f, goalRow[5]);
    EXPECT_FLOAT_EQ(0.3f, goalRow[6]);
    EXPECT_FLOAT_EQ(1.0f, goalRow[7]);

    state.time = 2.0;
    EXPECT_EQ(0.0f, episodeGoalRow(model, goal, state)[1]);

    Controls controls = restControls(model);
    controls.target[kKneeR] = -0.5;
    std::vector<float> const driveRow =
        episodeDriveRow(model, controls, 1.5f);
    uint32_t const actuated = actuatedCount(model);
    EXPECT_EQ(6u, actuated);
    ASSERT_EQ(driveRowSize(actuated), driveRow.size());
    EXPECT_EQ(-0.5f, driveRow[kKneeR]);
    EXPECT_EQ(1.5f, driveRow.back());

    uint64_t const noiseSeed = 0xFEDCBA9876543210ull;
    std::vector<float> const parameters =
        episodeParameters(model, 1.75, 0.5, noiseSeed);
    std::size_t const bodies = std::size_t(model.bodyCount);
    std::size_t const joints = std::size_t(model.jointCount);
    ASSERT_EQ(12 + 2 * bodies + 6 * joints, parameters.size());
    EXPECT_EQ(1.75f, parameters[0]);
    EXPECT_EQ(float(totalMass(model)), parameters[1]);
    EXPECT_EQ(0.5f, parameters[3]);
    EXPECT_EQ(float(model.bodyCount), parameters[6]);
    EXPECT_EQ(float(model.bones[0].length), parameters[8]);
    EXPECT_EQ(float(model.joints[0].strength), parameters[8 + 2 * bodies]);
    EXPECT_EQ(noiseSeed,
        episodeNoiseSeed(kEpisodeParameterVersion, parameters));
    EXPECT_FALSE(episodeNoiseSeed(1, parameters));
    EXPECT_FALSE(episodeNoiseSeed(kEpisodeParameterVersion, {}));
    std::vector<float> truncated = parameters;
    truncated.pop_back();
    EXPECT_FALSE(episodeNoiseSeed(kEpisodeParameterVersion, truncated));
    std::vector<float> badCount = parameters;
    badCount[6] = -1.0f;
    EXPECT_FALSE(episodeNoiseSeed(kEpisodeParameterVersion, badCount));
    badCount[6] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(episodeNoiseSeed(kEpisodeParameterVersion, badCount));

    Episode written = sampleEpisode();
    written.parameterVersion = kEpisodeParameterVersion;
    written.parameters = parameters;
    std::string const path = tempPath("episode_noise_seed.saep");
    ASSERT_TRUE(writeEpisode(path, written));
    Episode read;
    ASSERT_TRUE(readEpisode(path, read));
    std::remove(path.c_str());
    EXPECT_EQ(noiseSeed,
        episodeNoiseSeed(read.parameterVersion, read.parameters));
}
