#include <gtest/gtest.h>
#include <synthanim/dynamics.h>
#include <synthanim/model.h>
#include <synthanim/state.h>

using namespace synthanim;

TEST(SynthanimModel, humanBipedIsValid)
{
    Model const model = makeHumanBiped();
    EXPECT_EQ("", validate(model));
    EXPECT_EQ(9, dofCount(model));
    EXPECT_NEAR(75.0, totalMass(model), 1e-9);
}

TEST(SynthanimModel, restStateHasFlatFeetOnTheFloor)
{
    Model const model = makeHumanBiped();
    Terrain const terrain = flatTerrain();
    State const state = restState(model, terrain);

    for (int c = 0; c < model.contactCount; c += 2)
    {
        Vec2 const heel = pointPosition(model, state, model.contacts[c]);
        Vec2 const toe = pointPosition(model, state, model.contacts[c + 1]);
        EXPECT_NEAR(heel.y, toe.y, 1e-9);
        EXPECT_NEAR(0.0, heel.y, 1e-12);
        EXPECT_LT(heel.x, toe.x);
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
