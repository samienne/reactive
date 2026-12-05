#include <gtest/gtest.h>
#include <synthanim/dynamics.h>
#include <synthanim/model.h>
#include <synthanim/state.h>

using namespace synthanim;

TEST(SynthanimModel, humanBipedIsValid)
{
    Model const model = makeHumanBiped();
    EXPECT_EQ("", validate(model));
    EXPECT_EQ(11, dofCount(model));
    EXPECT_NEAR(75.0, totalMass(model), 1e-9);
}

TEST(SynthanimModel, restStateHasFlatFeetOnTheFloor)
{
    Model const model = makeHumanBiped();
    Terrain const terrain = flatTerrain();
    State const state = restState(model, terrain);

    for (int foot = 0; foot < footCount(model); ++foot)
    {
        auto const at = [&](FootContact point)
        {
            return pointPosition(model,
                state,
                model.contacts[footContact(foot, point)]);
        };
        Vec2 const heel = at(kHeelContact);
        Vec2 const ball = at(kBallContact);
        Vec2 const toe = at(kToeTipContact);
        EXPECT_NEAR(heel.y, toe.y, 1e-9);
        EXPECT_NEAR(heel.y, ball.y, 1e-9);
        EXPECT_NEAR(0.0, heel.y, 1e-12);
        EXPECT_LT(heel.x, ball.x);
        EXPECT_LT(ball.x, toe.x);
    }
}

TEST(SynthanimModel, toesArePassiveAndSplitTheFoot)
{
    Model const model = makeHumanBiped();
    EXPECT_EQ(2, footCount(model));
    for (int side = 0; side < 2; ++side)
    {
        int const foot = side == 0 ? kFootL : kFootR;
        int const toe = side == 0 ? kToeL : kToeR;
        Joint const& mtp = model.joints[side == 0 ? kMtpL : kMtpR];
        EXPECT_EQ(foot, mtp.parent);
        EXPECT_EQ(toe, (side == 0 ? kMtpL : kMtpR) + 1);
        EXPECT_FALSE(isActuated(mtp));
        EXPECT_GT(mtp.stiffness, 0.0);
        EXPECT_EQ(0.0, mtp.restAngle);
        EXPECT_NEAR(-0.35, mtp.minAngle, 1e-12);
        EXPECT_NEAR(1.05, mtp.maxAngle, 1e-12);

        BodyPoint const ball = model.contacts[footContact(side, kBallContact)];
        EXPECT_EQ(foot, ball.body);
        EXPECT_EQ(mtp.attach.x, ball.local.x);
        EXPECT_EQ(mtp.attach.y, ball.local.y);
        EXPECT_EQ(toe, model.contacts[footContact(side, kToeTipContact)].body);

        Bone const& rear = model.bones[foot];
        Bone const& toes = model.bones[toe];
        double const footMass = rear.mass + toes.mass;
        EXPECT_NEAR(0.0145 * 75.0, footMass, 1e-12);
        EXPECT_NEAR(0.2, toes.mass / footMass, 1e-12);
        double const comX = (rear.mass * rear.comOffset.x
                                + toes.mass * (ball.local.x + toes.comOffset.x))
            / footMass;
        EXPECT_NEAR(0.04 * 1.75, comX, 1e-12);
    }
    for (int j = 0; j < kMtpL; ++j)
    {
        EXPECT_TRUE(isActuated(model.joints[j]));
    }
}

TEST(SynthanimModel, validateRejectsChildBeforeParent)
{
    Model model = makeHumanBiped();
    model.joints[kKneeL].parent = kFootL;
    EXPECT_NE("", validate(model));
}

TEST(SynthanimModel, defaultEffortKeepsTheBipedUnchanged)
{
    Model const reference = makeHumanBiped();
    Model model = reference;
    applyEffort(model, effortTone(kDefaultEffort));
    for (int j = 0; j < model.jointCount; ++j)
    {
        EXPECT_EQ(reference.joints[j].restAngle, model.joints[j].restAngle);
        EXPECT_EQ(reference.joints[j].kp, model.joints[j].kp);
        EXPECT_EQ(reference.joints[j].kd, model.joints[j].kd);
    }
    EXPECT_EQ(1.0, effortTone(kDefaultEffort).effortWeightScale);
}

TEST(SynthanimModel, effortEndpoints)
{
    EffortTone const relaxed = effortTone(0.0);
    EXPECT_EQ(0.0, relaxed.knee);
    EXPECT_NEAR(0.4, relaxed.kpScale, 1e-12);
    EXPECT_NEAR(4.0, relaxed.effortWeightScale, 1e-12);

    EffortTone const tense = effortTone(1.0);
    EXPECT_NEAR(-0.4, tense.knee, 1e-12);
    EXPECT_NEAR(2.0, tense.kpScale, 1e-12);
    EXPECT_NEAR(0.25, tense.effortWeightScale, 1e-12);

    EXPECT_EQ(relaxed.knee, effortTone(-1.0).knee);
    EXPECT_EQ(tense.knee, effortTone(2.0).knee);

    for (double effort : { 0.0, 0.5, 1.0 })
    {
        Model model = makeHumanBiped();
        applyEffort(model, effortTone(effort));
        EXPECT_EQ("", validate(model));
    }
}

TEST(SynthanimModel, effortIsMonotonic)
{
    EffortTone previous = effortTone(0.0);
    for (int i = 1; i <= 20; ++i)
    {
        EffortTone const tone = effortTone(i / 20.0);
        EXPECT_GT(tone.hip, previous.hip);
        EXPECT_LT(tone.knee, previous.knee);
        EXPECT_GT(tone.ankle, previous.ankle);
        EXPECT_GT(tone.kpScale, previous.kpScale);
        EXPECT_GT(tone.kdScale, previous.kdScale);
        EXPECT_LT(tone.effortWeightScale, previous.effortWeightScale);
        previous = tone;
    }
}

TEST(SynthanimModel, effortKeepsTheFeetFlatAndTheHipOverThem)
{
    Terrain const terrain = flatTerrain();
    auto const hipOverHeel = [&](Model const& model)
    {
        State const state = restState(model, terrain);
        return state.q[0]
            - pointPosition(model, state, model.contacts[0]).x;
    };
    Model const reference = makeHumanBiped();
    for (double effort : { 0.0, 1.0 })
    {
        Model model = reference;
        applyEffort(model, effortTone(effort));
        State const state = restState(model, terrain);
        for (int c = 0; c < model.contactCount; ++c)
        {
            Vec2 const p = pointPosition(model, state, model.contacts[c]);
            EXPECT_NEAR(0.0, p.y, 1e-9);
        }
        EXPECT_NEAR(hipOverHeel(reference), hipOverHeel(model), 0.01);
    }
}
