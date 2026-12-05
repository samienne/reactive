#include <gtest/gtest.h>
#include <synthanim/valuenet.h>

#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

using namespace synthanim;

namespace
{
    // One dof, no contacts: the features are v, margin, support, effort.
    char const* const kTinyNet = "synthanim-valuenet 1\n"
                                 "dofs 1 contacts 0 inputs 4\n"
                                 "mean 0 0 0 0\n"
                                 "std 1 1 1 0.5\n"
                                 "layers 2\n"
                                 "4 2 relu\n"
                                 "1 1 0 0\n"
                                 "0 0 -1 1\n"
                                 "0 -1\n"
                                 "2 1 sigmoid\n"
                                 "2 3\n"
                                 "-1\n";

    std::string tempPath(char const* name)
    {
        return std::string(::testing::TempDir()) + name;
    }

    std::string writeText(char const* name, std::string const& text)
    {
        std::string const path = tempPath(name);
        std::ofstream(path) << text;
        return path;
    }
} // namespace

TEST(SynthanimValueNet, featuresDropRootXAndFlagSupport)
{
    float const nan = std::numeric_limits<float>::quiet_NaN();
    std::vector<float> row = {
        0.5f, 10.0f, 1.0f, 2.0f, 3.0f, 1.0f, 0.0f, 50.0f, 0.0f, nan
    };
    ASSERT_EQ(10u, valueFeatureCount(2, 2));
    std::vector<float> features(10);
    valueFeatures(row.data(), 2, 2, 0.75f, features.data());
    std::vector<float> const expected = {
        1.0f, 2.0f, 3.0f, 1.0f, 0.0f, 50.0f, 0.0f, 0.0f, 0.0f
    };
    std::vector<float> const head(features.begin(), features.end() - 1);
    EXPECT_EQ(expected, head);
    EXPECT_EQ(0.75f, features.back());

    row.back() = 0.1f;
    valueFeatures(row.data(), 2, 2, 0.75f, features.data());
    EXPECT_EQ(0.1f, features[7]);
    EXPECT_EQ(1.0f, features[8]);
}

TEST(SynthanimValueNet, tinyNetHasKnownOutput)
{
    std::string const path = writeText("valuenet_tiny.net", kTinyNet);
    ValueNet net;
    ASSERT_TRUE(net.load(path));
    std::remove(path.c_str());
    EXPECT_EQ(4u, net.inputCount());

    float const supported[] = { 0.0f, 5.0f, 1.0f, 0.5f };
    EXPECT_NEAR(1.0 / (1.0 + std::exp(-2.0)),
        net.evaluateRow(supported, 0.25f),
        1e-12);
    float const unsupported[] = {
        0.0f, 5.0f, 1.0f, std::numeric_limits<float>::quiet_NaN()
    };
    EXPECT_NEAR(1.0 / (1.0 + std::exp(-1.0)),
        net.evaluateRow(unsupported, 0.25f),
        1e-12);
}

TEST(SynthanimValueNet, rejectsMismatchedLayers)
{
    std::string text = kTinyNet;
    text.replace(text.find("2 1 sigmoid"), 11, "3 1 sigmoid");
    std::string const path = writeText("valuenet_bad.net", text);
    ValueNet net;
    EXPECT_FALSE(net.load(path));
    std::remove(path.c_str());
    EXPECT_FALSE(net.load(tempPath("valuenet_missing.net")));
}

TEST(SynthanimValueNet, matchesPythonOnParityFixture)
{
    ValueNet net;
    ASSERT_TRUE(net.load("src/synthanim/test/data/valuenet_parity.net"));
    std::ifstream in("src/synthanim/test/data/valuenet_parity.txt");
    uint32_t dofs = 0;
    uint32_t contacts = 0;
    uint32_t count = 0;
    ASSERT_TRUE(bool(in >> dofs >> contacts >> count));
    ASSERT_EQ(net.dofs(), dofs);
    ASSERT_EQ(net.contacts(), contacts);
    ASSERT_GT(count, 0u);
    std::vector<float> row(1 + 2 * dofs + 2 * contacts + 1);
    for (uint32_t n = 0; n < count; ++n)
    {
        float effort = 0.0f;
        std::string margin;
        double expected = 0.0;
        in >> effort;
        for (std::size_t i = 0; i + 1 < row.size(); ++i)
        {
            in >> row[i];
        }
        in >> margin >> expected;
        ASSERT_TRUE(bool(in));
        row.back() = margin == "nan"
            ? std::numeric_limits<float>::quiet_NaN()
            : std::stof(margin);
        EXPECT_NEAR(expected, net.evaluateRow(row.data(), effort), 1e-5)
            << "row " << n;
    }
}
