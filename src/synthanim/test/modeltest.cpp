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
