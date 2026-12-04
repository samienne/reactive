#include "scene.h"

#include <r3/driver.h>

#include <synthanim/state.h>
#include <synthanim/terrain.h>

#include <bq/signal/constant.h>
#include <bq/signal/input.h>

#include <gtest/gtest.h>

#include <vector>

namespace
{
    animview::Trajectory makeTrajectory()
    {
        animview::Trajectory trajectory;
        trajectory.model = synthanim::makeHumanBiped(1.75, 75);
        trajectory.terrain = synthanim::flatTerrain();
        trajectory.dt = 0.01;
        synthanim::State const rest = synthanim::restState(
                trajectory.model,
                trajectory.terrain);
        for (int i = 0; i < 3; ++i)
        {
            trajectory.states.push_back(rest);
            trajectory.states.back().time = 0.01 * i;
        }
        return trajectory;
    }

    std::vector<animview::Ghost> makeGhosts(
            animview::Trajectory const& trajectory,
            std::vector<int> const& rollouts)
    {
        std::vector<animview::Ghost> ghosts;
        for (int rollout : rollouts)
        {
            animview::Ghost ghost;
            ghost.rollout = rollout;
            ghost.states = trajectory.states;
            ghost.dt = trajectory.dt;
            ghosts.push_back(ghost);
        }
        return ghosts;
    }

    // Ground, skeleton, shadow and marks come before the ghosts.
    size_t const fixedCount = 4;

    struct SceneHarness
    {
        SceneHarness() :
            trajectory(makeTrajectory()),
            options(bq::signal::makeInput(animview::SceneOptions())),
            shown(bq::signal::makeInput(std::vector<int>{ 3, 5, 7 })),
            driver(animview::forward(animview::makeScene(
                            trajectory,
                            r3::constant(r3::Playback()),
                            r3::constant(animview::Orbit()),
                            makeGhosts(trajectory, { 3, 5, 7 }),
                            shown.signal,
                            options.signal)))
        {
        }

        bool step()
        {
            return driver.update();
        }

        r3::ProviderList providers() const
        {
            return driver.slot().read(r3::Time(0)).providers;
        }

        animview::Trajectory trajectory;
        decltype(bq::signal::makeInput(animview::SceneOptions())) options;
        decltype(bq::signal::makeInput(std::vector<int>())) shown;
        r3::Driver driver;
    };
} // anonymous namespace

TEST(AnimviewScene, drawsEveryPartAndOneProviderPerGhost)
{
    SceneHarness run;
    EXPECT_EQ(fixedCount + 3, run.providers().size());
    EXPECT_FALSE(run.step());
}

TEST(AnimviewScene, shadowToggleRemovesAndRestoresOneProvider)
{
    SceneHarness run;
    r3::ProviderList const before = run.providers();

    animview::SceneOptions options;
    options.shadow = false;
    run.options.handle.set(options);
    EXPECT_TRUE(run.step());
    r3::ProviderList const off = run.providers();
    ASSERT_EQ(before.size() - 1, off.size());
    EXPECT_EQ(before[1], off[1]);
    EXPECT_EQ(before[3], off[2]);

    options.shadow = true;
    run.options.handle.set(options);
    EXPECT_TRUE(run.step());
    EXPECT_EQ(before, run.providers());
}

TEST(AnimviewScene, marksToggleRemovesOneProvider)
{
    SceneHarness run;
    r3::ProviderList const before = run.providers();

    animview::SceneOptions options;
    options.marks = false;
    run.options.handle.set(options);
    EXPECT_TRUE(run.step());
    r3::ProviderList const off = run.providers();
    ASSERT_EQ(before.size() - 1, off.size());
    EXPECT_EQ(before[2], off[2]);
    EXPECT_EQ(before[4], off[3]);
}

TEST(AnimviewScene, ghostsKeepTheirProviderWhileShown)
{
    SceneHarness run;
    r3::ProviderList const before = run.providers();

    run.shown.handle.set(std::vector<int>{ 3, 7 });
    EXPECT_TRUE(run.step());
    r3::ProviderList const fewer = run.providers();
    ASSERT_EQ(fixedCount + 2, fewer.size());
    EXPECT_EQ(before[fixedCount], fewer[fixedCount]);
    EXPECT_EQ(before[fixedCount + 2], fewer[fixedCount + 1]);

    run.shown.handle.set(std::vector<int>{ 3, 5, 7, 9 });
    EXPECT_TRUE(run.step());
    r3::ProviderList const more = run.providers();
    ASSERT_EQ(fixedCount + 3, more.size());
    EXPECT_EQ(before[fixedCount], more[fixedCount]);
    EXPECT_NE(before[fixedCount + 1], more[fixedCount + 1]);
    EXPECT_EQ(before[fixedCount + 2], more[fixedCount + 2]);
}

TEST(AnimviewScene, ghostAlphaRebuildsOnlyTheGhosts)
{
    SceneHarness run;
    r3::ProviderList const before = run.providers();

    animview::SceneOptions options;
    options.ghostAlpha = 0.5f;
    run.options.handle.set(options);
    EXPECT_TRUE(run.step());
    r3::ProviderList const after = run.providers();
    ASSERT_EQ(before.size(), after.size());
    for (size_t i = 0; i < fixedCount; ++i)
    {
        EXPECT_EQ(before[i], after[i]);
    }
    for (size_t i = fixedCount; i < after.size(); ++i)
    {
        EXPECT_NE(before[i], after[i]);
    }
}
