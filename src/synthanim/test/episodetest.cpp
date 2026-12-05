#include "testmodels.h"

#include <gtest/gtest.h>
#include <synthanim/episode.h>

#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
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
        EpisodeWindow window;
        window.step = 100;
        window.row.assign(size, -2.0f);
        episode.windows.push_back(window);
        episode.rollouts.push_back({ 0, 3, 7, 1, 250, 12.5f, -0.25f });
        episode.rollouts.push_back({ 0, 15, 128, 0, 900, 3.0f, 0.05f });
        return episode;
    }

    std::string tempPath(char const* name)
    {
        return std::string(::testing::TempDir()) + name;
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

    EXPECT_EQ(written.dofs, read.dofs);
    EXPECT_EQ(written.contacts, read.contacts);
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

    ASSERT_EQ(1u, read.windows.size());
    EXPECT_EQ(100u, read.windows[0].step);
    EXPECT_EQ(written.windows[0].row, read.windows[0].row);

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
