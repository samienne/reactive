#include "ghosts.h"
#include "glue.h"

#include <r3/drawlist.h>
#include <r3/view.h>

#include <synthanim/rollout.h>

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace
{
    synthanim::RolloutRecord record(
            synthanim::RolloutLogContents const& log,
            uint32_t window,
            uint32_t sample,
            double bend,
            double cost)
    {
        synthanim::ModelRecord const& model = log.models.front();
        synthanim::GoalRecord const& goal = log.goals.front();

        synthanim::RolloutRecord r{};
        r.window = window;
        r.sample = sample;
        r.start = synthanim::restState(model.model, model.terrain);
        r.start.time = 0.25 * window;
        r.spline.t0 = r.start.time;
        r.spline.spacing = 0.02;
        r.spline.knotCount = 3;
        for (int k = 0; k < r.spline.knotCount; ++k)
        {
            r.spline.knots[k] = synthanim::restControls(model.model);
            r.spline.knots[k].target[0] += bend * k;
        }
        r.dt = 0.001;
        r.steps = 40;

        synthanim::Workspace workspace;
        synthanim::RolloutResult const result = synthanim::rollout(
                {
                    &model.model,
                    &model.terrain,
                    r.start,
                    &r.spline,
                    r.steps,
                    r.dt,
                    &goal.goal,
                    &goal.weights,
                    nullptr,
                },
                workspace);
        r.stepsRun = result.stepsRun;
        r.end = result.end;
        r.cost.total = cost;
        return r;
    }

    synthanim::RolloutLogContents makeLog()
    {
        synthanim::RolloutLogContents log{};
        synthanim::Model const model = synthanim::makeHumanBiped(1.75, 75);
        synthanim::Terrain const terrain = synthanim::flatTerrain();
        log.models.push_back({ model, terrain });
        log.goals.push_back({ { 1.0, -1, 0.0, 0.0 }, {}, {} });
        log.rollouts.push_back(record(log, 0, 0, 0.0, 1.0));
        double const costs[] = { 5.0, 1.0, 4.0, 2.0, 3.0 };
        for (uint32_t s = 0; s < 5; ++s)
        {
            log.rollouts.push_back(record(log, 1, s, 0.1 * s, costs[s]));
        }
        return log;
    }
} // anonymous namespace

TEST(AnimviewGhosts, picksASpreadByCostAndReplays)
{
    synthanim::RolloutLogContents const log = makeLog();
    animview::GhostPick const pick = animview::pickGhosts(log, 1, 3);
    ASSERT_TRUE(pick.error.empty()) << pick.error;
    EXPECT_TRUE(pick.skipped.empty());

    std::vector<animview::Ghost> const& ghosts = pick.ghosts;
    ASSERT_EQ(3u, ghosts.size());
    EXPECT_EQ(1.0, ghosts[0].cost);
    EXPECT_EQ(3.0, ghosts[1].cost);
    EXPECT_EQ(5.0, ghosts[2].cost);
    EXPECT_EQ(2, ghosts[0].rollout);
    EXPECT_EQ(5, ghosts[1].rollout);
    EXPECT_EQ(1, ghosts[2].rollout);
    for (animview::Ghost const& ghost : ghosts)
    {
        EXPECT_EQ(0.001, ghost.dt);
        ASSERT_FALSE(ghost.states.empty());
        EXPECT_EQ(0.25, ghost.states.front().time);
    }
    EXPECT_EQ(log.rollouts[1].end.q[3], ghosts[2].states.back().q[3]);
}

TEST(AnimviewGhosts, givesAllWhenAskedForMore)
{
    animview::GhostPick const pick = animview::pickGhosts(makeLog(), 1, 9);
    ASSERT_TRUE(pick.error.empty()) << pick.error;
    EXPECT_EQ(5u, pick.ghosts.size());
}

TEST(AnimviewGhosts, rejectsMissingWindow)
{
    animview::GhostPick const pick = animview::pickGhosts(makeLog(), 4, 3);
    EXPECT_TRUE(pick.ghosts.empty());
    EXPECT_NE(std::string::npos, pick.error.find("no rollouts"));
}

TEST(AnimviewGhosts, toleratesLastDigitsButSkipsAChangedRollout)
{
    synthanim::RolloutLogContents log = makeLog();
    log.rollouts[1].end.q[0] += 1e-12;
    log.rollouts[1].end.q[1] *= 1.0 + 1e-9;
    log.rollouts[2].end.q[0] += 1e-3;
    animview::GhostPick const pick = animview::pickGhosts(log, 1, 5);
    EXPECT_TRUE(pick.error.empty()) << pick.error;
    EXPECT_EQ(4u, pick.ghosts.size());
    ASSERT_EQ(1u, pick.skipped.size());
    EXPECT_NE(std::string::npos, pick.skipped[0].find("rollout 0/1"));
    EXPECT_NE(std::string::npos, pick.skipped[0].find("does not reproduce"));
}

TEST(AnimviewGhosts, failsWhenNothingReproduces)
{
    synthanim::RolloutLogContents log = makeLog();
    for (synthanim::RolloutRecord& record : log.rollouts)
    {
        record.end.v[1] = std::numeric_limits<double>::quiet_NaN();
    }
    animview::GhostPick const pick = animview::pickGhosts(log, 1, 2);
    EXPECT_TRUE(pick.ghosts.empty());
    EXPECT_EQ(2u, pick.skipped.size());
    EXPECT_NE(std::string::npos, pick.error.find("reproduces"));
}

TEST(AnimviewGhosts, rejectsRecordsItCannotReplay)
{
    auto const errorFor = [](auto&& damage)
    {
        synthanim::RolloutLogContents log = makeLog();
        damage(log.rollouts[3]);
        return animview::pickGhosts(log, 1, 1).error;
    };
    using Record = synthanim::RolloutRecord;
    EXPECT_NE(
            std::string::npos,
            errorFor([](Record& r) { r.modelId = 7; }).find("missing"));
    EXPECT_NE(
            std::string::npos,
            errorFor([](Record& r) { r.goalId = 7; }).find("missing"));
    EXPECT_NE(
            std::string::npos,
            errorFor([](Record& r) { r.steps = -1; }).find("steps"));
    EXPECT_NE(
            std::string::npos,
            errorFor([](Record& r) { r.steps = 1 << 30; }).find("steps"));
    EXPECT_NE(
            std::string::npos,
            errorFor([](Record& r) { r.stepsRun = 41; }).find("ran"));
    EXPECT_NE(
            std::string::npos,
            errorFor([](Record& r) { r.dt = 0.0; }).find("time step"));
    EXPECT_NE(
            std::string::npos,
            errorFor([](Record& r) { r.spline.knotCount = 17; })
                .find("knots"));
    EXPECT_NE(
            std::string::npos,
            errorFor([](Record& r) { r.spline.spacing = -1.0; })
                .find("spacing"));
}

TEST(AnimviewGhosts, rejectsAnInvalidGoal)
{
    synthanim::RolloutLogContents log = makeLog();
    log.goals[0].goal.stepFoot = 5;
    animview::GhostPick const pick = animview::pickGhosts(log, 1, 1);
    EXPECT_TRUE(pick.ghosts.empty());
    EXPECT_NE(std::string::npos, pick.error.find("invalid goal"));
}

TEST(AnimviewGhosts, ranksNanCostLast)
{
    synthanim::RolloutLogContents log = makeLog();
    log.rollouts[2].cost.total = std::numeric_limits<double>::quiet_NaN();
    animview::GhostPick const pick = animview::pickGhosts(log, 1, 5);
    ASSERT_EQ(5u, pick.ghosts.size());
    EXPECT_EQ(2.0, pick.ghosts[0].cost);
    EXPECT_TRUE(std::isnan(pick.ghosts[4].cost));
}

TEST(AnimviewGhosts, readsAMissingLogAsAnError)
{
    animview::GhostPick const pick =
        animview::readGhosts("no/such/rollout.log", 0, 1);
    EXPECT_TRUE(pick.ghosts.empty());
    EXPECT_NE(std::string::npos, pick.error.find("cannot read"));
}

TEST(AnimviewGhosts, skeletonsShowOnlyInsideTheirTrackAtTheGivenAlpha)
{
    synthanim::Model const model = synthanim::makeHumanBiped(1.75, 75);
    r3::SkeletonShape const shape = animview::bipedShape(model);
    auto track = std::make_shared<r3::PoseTrack>();
    track->start = r3::Time(1000000);
    track->step = r3::Time(10000);
    r3::Pose const pose = animview::toPose(
            model,
            synthanim::restState(model, synthanim::flatTerrain()));
    track->poses = { pose, pose, pose };

    auto const itemsAt = [&](r3::Time t)
    {
        r3::DrawList list;
        animview::ghostSkeletons(shape, { track }, 0.25f, r3::constant(t))
            ->emit(list, r3::View(), r3::Time(0));
        return list.getItems();
    };

    std::vector<r3::DrawItem> const inside = itemsAt(r3::Time(1010000));
    ASSERT_FALSE(inside.empty());
    for (r3::DrawItem const& item : inside)
    {
        EXPECT_FLOAT_EQ(0.25f, item.object.color.w());
        EXPECT_TRUE(item.material->isBlended());
    }
    EXPECT_TRUE(itemsAt(r3::Time(999999)).empty());
    EXPECT_TRUE(itemsAt(r3::Time(1020001)).empty());
}
