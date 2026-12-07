#include "ownedcache.h"

#include <gtest/gtest.h>

#include <memory>
#include <vector>

using namespace r3;

TEST(R3OwnedCache, findsInsertedValue)
{
    OwnedCache<int, int> cache;
    auto const object = std::make_shared<int const>(1);

    cache.insert(object, 10);

    ASSERT_NE(nullptr, cache.find(object.get()));
    EXPECT_EQ(10, *cache.find(object.get()));
}

TEST(R3OwnedCache, evictsOnlyEntriesNobodyElseHolds)
{
    OwnedCache<int, int> cache;
    auto const kept = std::make_shared<int const>(1);
    auto dropped = std::make_shared<int const>(2);
    int const* const droppedKey = dropped.get();

    cache.insert(kept, 10);
    cache.insert(dropped, 20);
    dropped.reset();

    std::vector<int const*> const evicted = cache.evictUnshared();

    EXPECT_EQ(std::vector<int const*>{ droppedKey }, evicted);
    EXPECT_EQ(1u, cache.size());
    EXPECT_NE(nullptr, cache.find(kept.get()));
}

TEST(R3OwnedCache, keepsObjectAliveUntilEvicted)
{
    OwnedCache<int, int> cache;
    auto object = std::make_shared<int const>(1);
    std::weak_ptr<int const> const weak = object;

    cache.insert(std::move(object), 10);

    EXPECT_FALSE(weak.expired());
    EXPECT_EQ(1u, cache.evictUnshared().size());
    EXPECT_TRUE(weak.expired());
}
