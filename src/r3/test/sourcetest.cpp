#include <r3/source.h>

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace r3;

namespace
{
    struct NoEquality
    {
    };
} // anonymous namespace

TEST(R3Source, constantReadsValueAtAnyTime)
{
    Source<int> source = constant(5);

    EXPECT_EQ(5, source.read(Time(0)));
    EXPECT_EQ(5, source.read(Time(1000000)));
    EXPECT_EQ(0u, source.version());
}

TEST(R3Source, mutableSetBumpsVersionForAllCopies)
{
    MutableSource<std::string> writer(std::string("a"));
    Source<std::string> source = writer.source();
    Source<std::string> copy = source;

    uint64_t const before = source.version();
    writer.set("b");

    EXPECT_EQ("b", source.read(Time(0)));
    EXPECT_EQ("b", copy.read(Time(0)));
    EXPECT_NE(before, copy.version());
}

TEST(R3Source, mutableSetFromAnotherThread)
{
    MutableSource<int> writer(0);
    Source<int> source = writer.source();

    std::thread thread([writer]() mutable
            {
                for (int i = 1; i <= 1000; ++i)
                {
                    writer.set(i);
                }
            });

    int last = 0;
    while (last < 1000)
    {
        int const value = source.read(Time(0));
        EXPECT_GE(value, last);
        last = value;
    }

    thread.join();
    EXPECT_EQ(1000u, source.version());
}

TEST(R3Source, readVersionedPairsValueWithItsVersion)
{
    EXPECT_EQ(0u, constant(5).readVersioned(Time(0)).version);

    MutableSource<int> writer(0);
    Source<int> source = writer.source();

    std::thread thread([writer]() mutable
            {
                for (int i = 1; i <= 1000; ++i)
                {
                    writer.set(i);
                }
            });

    Versioned<int> last{ 0, 0 };
    while (last.value < 1000)
    {
        last = source.readVersioned(Time(0));
        ASSERT_EQ(static_cast<uint64_t>(last.value), last.version);
    }

    thread.join();
}

TEST(R3Source, mapReadsFunctionOfTimeAndInputs)
{
    MutableSource<int> a(2);
    Source<int> const b = constant(10);

    Source<long long> const sum = map(
            [](Time time, int x, int y)
            {
                return static_cast<long long>(time.count()) + x * y;
            },
            a.source(),
            b);

    EXPECT_EQ(20, sum.read(Time(0)));
    EXPECT_EQ(25, sum.read(Time(5)));

    a.set(3);
    EXPECT_EQ(30, sum.read(Time(0)));
}

TEST(R3Source, mapVersionIsSumOfInputVersions)
{
    MutableSource<int> a(0);
    MutableSource<int> b(0);
    Source<int> const both = map(
            [](Time, int x, int y)
            {
                return x + y;
            },
            a.source(),
            b.source());

    EXPECT_EQ(0u, both.version());

    a.set(1);
    EXPECT_EQ(1u, both.version());

    b.set(1);
    b.set(2);
    EXPECT_EQ(3u, both.version());

    Versioned<int> const read = both.readVersioned(Time(0));
    EXPECT_EQ(3, read.value);
    EXPECT_EQ(3u, read.version);
}

TEST(R3Source, mapReadVersionedPairsValueWithItsVersion)
{
    MutableSource<int> writer(0);
    Source<int> const doubled = map(
            [](Time, int x)
            {
                return 2 * x;
            },
            writer.source());

    std::thread thread([writer]() mutable
            {
                for (int i = 1; i <= 1000; ++i)
                {
                    writer.set(i);
                }
            });

    Versioned<int> last{ 0, 0 };
    while (last.value < 2000)
    {
        last = doubled.readVersioned(Time(0));
        ASSERT_EQ(static_cast<uint64_t>(last.value), 2 * last.version);
    }

    thread.join();
}

TEST(R3Source, identicalSourcesShareState)
{
    MutableSource<int> input(1);
    Source<int> const a = input.source();
    Source<int> const b = input.source();

    EXPECT_TRUE(identical(a, b));
    EXPECT_FALSE(identical(a, constant(1)));

    input.set(2);
    EXPECT_TRUE(identical(a, b));
}

TEST(R3Source, identicalPointersCompareAddresses)
{
    auto const a = std::make_shared<NoEquality const>();
    auto const b = std::make_shared<NoEquality const>();

    EXPECT_TRUE(identical(a, a));
    EXPECT_FALSE(identical(a, b));
}

TEST(R3Source, identicalVectorsCompareElements)
{
    Source<int> const a = constant(1);
    Source<int> const b = constant(1);

    EXPECT_TRUE(identical(std::vector<Source<int>>{ a, b },
                std::vector<Source<int>>{ a, b }));
    EXPECT_FALSE(identical(std::vector<Source<int>>{ a, b },
                std::vector<Source<int>>{ b, a }));
    EXPECT_FALSE(identical(std::vector<Source<int>>{ a },
                std::vector<Source<int>>{ a, b }));
    EXPECT_TRUE(identical(std::vector<int>{ 1, 2 }, std::vector<int>{ 1, 2 }));
}

TEST(R3Source, identicalOtherwiseUsesEquality)
{
    EXPECT_TRUE(identical(std::string("a"), std::string("a")));
    EXPECT_FALSE(identical(1.0f, 2.0f));

    static_assert(detail::HasIdentical<int>::value);
    static_assert(detail::HasIdentical<Source<NoEquality>>::value);
    static_assert(detail::HasIdentical<std::shared_ptr<NoEquality>>::value);
    static_assert(!detail::HasIdentical<NoEquality>::value);
    static_assert(!detail::HasIdentical<std::vector<NoEquality>>::value);
    static_assert(
            detail::HasIdentical<std::vector<Source<NoEquality>>>::value);
}
