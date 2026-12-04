#include "gl/drawsort.h"

#include <gtest/gtest.h>

#include <cmath>
#include <vector>

using namespace ase;

namespace
{
    int targets[2];
    void const* const targetA = &targets[0];
    void const* const targetB = &targets[1];

    std::vector<size_t> sortKeys(std::vector<DrawKey> const& keys)
    {
        DrawSort sort;
        return sort.sort(keys);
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
    std::vector<DrawKey> keys;
    for (int i = 0; i < 64; ++i)
    {
        keys.push_back({ targetA, true, i % 3 == 0 ? nan : float(i) });
    }

    std::vector<size_t> const order = sortKeys(keys);

    ASSERT_EQ(keys.size(), order.size());
    for (size_t i = 0; i < 22; ++i)
    {
        EXPECT_EQ(i * 3, order[i]);
    }
    for (size_t i = 23; i < order.size(); ++i)
    {
        EXPECT_GT(keys[order[i - 1]].z, keys[order[i]].z);
    }
}
