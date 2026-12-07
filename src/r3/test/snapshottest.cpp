#include <r3/snapshot.h>

#include <gtest/gtest.h>

#include <cmath>
#include <limits>

TEST(R3Snapshot, linearToSrgb8EncodesAndClamps)
{
    EXPECT_EQ(0, r3::linearToSrgb8(0.0f));
    EXPECT_EQ(255, r3::linearToSrgb8(1.0f));
    EXPECT_EQ(188, r3::linearToSrgb8(0.5f));
    EXPECT_EQ(0, r3::linearToSrgb8(-2.0f));
    EXPECT_EQ(255, r3::linearToSrgb8(7.0f));
    EXPECT_EQ(
            0,
            r3::linearToSrgb8(std::numeric_limits<float>::quiet_NaN()));
}
