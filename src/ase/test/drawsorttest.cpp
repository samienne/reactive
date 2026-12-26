#include "gl/drawsort.h"

#include <ase/rendercommand.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <variant>
#include <vector>

using namespace ase;

namespace
{
    int targets[2];
    void const* const targetA = &targets[0];
    void const* const targetB = &targets[1];

    std::vector<size_t> sortKeys(std::vector<DrawKey> const& keys)
    {
        std::vector<size_t> order(keys.size());
        std::iota(order.begin(), order.end(), size_t(0));
        sortDraws(
                order.begin(),
                order.end(),
                [&keys](size_t i)
                {
                    return keys[i];
                });
        return order;
    }
} // anonymous namespace

TEST(DrawSort, opaqueDrawsKeepSubmissionOrder)
{
    std::vector<DrawKey> keys{
        { targetA, false, 0.9f },
        { targetA, false, 0.1f },
        { targetA, false, 0.5f },
        { targetA, false, 0.1f }
    };

    EXPECT_EQ(std::vector<size_t>({ 0, 1, 2, 3 }), sortKeys(keys));
}

TEST(DrawSort, targetsGroupedByFirstAppearance)
{
    std::vector<DrawKey> keys{
        { targetB, false, 0.0f },
        { targetA, false, 0.0f },
        { targetB, false, 0.0f },
        { targetA, false, 0.0f }
    };

    EXPECT_EQ(std::vector<size_t>({ 0, 2, 1, 3 }), sortKeys(keys));
}

TEST(DrawSort, opaqueBeforeBlendedWithinTarget)
{
    std::vector<DrawKey> keys{
        { targetA, true, 0.5f },
        { targetA, false, 0.5f },
        { targetB, true, 0.5f },
        { targetB, false, 0.5f },
        { targetA, false, 0.5f }
    };

    EXPECT_EQ(std::vector<size_t>({ 1, 4, 0, 3, 2 }), sortKeys(keys));
}

TEST(DrawSort, blendedBackToFrontWithStableTies)
{
    std::vector<DrawKey> keys{
        { targetA, true, 0.2f },
        { targetA, true, 0.8f },
        { targetA, true, 0.5f },
        { targetA, true, 0.8f },
        { targetA, true, 0.2f }
    };

    EXPECT_EQ(std::vector<size_t>({ 1, 3, 2, 0, 4 }), sortKeys(keys));
}

TEST(DrawSort, nanZIsFarthest)
{
    float const nan = std::nanf("");
    size_t const count = 64;
    size_t const nanCount = (count + 2) / 3;
    std::vector<DrawKey> keys;
    for (size_t i = 0; i < count; ++i)
    {
        keys.push_back({ targetA, true, i % 3 == 0 ? nan : float(i) });
    }

    std::vector<size_t> const order = sortKeys(keys);

    ASSERT_EQ(count, order.size());
    for (size_t i = 0; i < nanCount; ++i)
    {
        EXPECT_EQ(i * 3, order[i]);
    }
    for (size_t i = nanCount + 1; i < count; ++i)
    {
        EXPECT_GT(keys[order[i - 1]].z, keys[order[i]].z);
    }
}

TEST(DrawSort, sortsRenderCommands)
{
    std::vector<RenderCommand> commands;
    for (size_t i = 0; i < 8; ++i)
    {
        commands.emplace_back(FenceCommand{ Fence(nullptr) });
    }

    sortDraws(
            commands.begin(),
            commands.end(),
            [](RenderCommand const&)
            {
                return DrawKey{ targetA, false, 0.0f };
            });

    ASSERT_EQ(8u, commands.size());
    for (RenderCommand const& command : commands)
    {
        EXPECT_TRUE(std::holds_alternative<FenceCommand>(command));
    }
}

TEST(DrawSort, longRunsAreStable)
{
    size_t const count = 256;
    std::vector<DrawKey> keys;
    for (size_t i = 0; i < count; ++i)
    {
        keys.push_back({
                i % 3 == 0 ? targetB : targetA,
                i % 2 == 0,
                float(i % 4)
                });
    }

    std::vector<size_t> expected(count);
    std::iota(expected.begin(), expected.end(), size_t(0));
    std::stable_sort(
            expected.begin(),
            expected.end(),
            [&keys](size_t i, size_t j)
            {
                if (keys[i].target != keys[j].target)
                {
                    return keys[i].target == targetB;
                }

                if (keys[i].blend != keys[j].blend)
                {
                    return keys[j].blend;
                }

                return keys[i].blend && keys[i].z > keys[j].z;
            });

    EXPECT_EQ(expected, sortKeys(keys));
}
