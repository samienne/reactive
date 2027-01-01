#include <pmr/heap.h>
#include <pmr/new_delete_resource.h>
#include <pmr/polymorphic_allocator.h>
#include <pmr/shared_ptr.h>
#include <pmr/statistics_resource.h>
#include <pmr/unique_ptr.h>
#include <pmr/vector.h>

#include <gtest/gtest.h>

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

using namespace pmr;

using vv = pmr::vector<int>;
static_assert(std::is_nothrow_move_constructible_v<vv>, "");
static_assert(std::is_nothrow_move_assignable_v<vv>, "");

class TraceResource : public memory_resource
{
public:
    TraceResource(memory_resource* upstream) :
        upstream_(upstream)
    {
    }

    ~TraceResource()
    {
        assert(allocations_.empty());
    }

    std::size_t getAllocationCount() const
    {
        return allocationCount_;
    }

    std::size_t getTotalAllocation() const
    {
        return totalAllocation_;
    }

private:
    void* do_allocate(std::size_t size, std::size_t alignment) override
    {
        totalAllocation_ += size;
        allocationCount_ += 1;

        void* p = upstream_->allocate(size, alignment);
        allocations_.push_back(Allocation{ p, size, alignment });

        return p;
    }

    void do_deallocate(void* p, std::size_t size, std::size_t alignment) override
    {
        bool found = false;
        for (auto i = allocations_.begin(); i != allocations_.end(); ++i)
        {
            Allocation& a = *i;
            if (a.p == p)
            {
                if (a.size != size)
                {
                    std::cout << "size mismatch: " << a.size << " != " << size
                        << std::endl;
                }

                if (a.alignment != alignment)
                {
                    std::cout << "alignment mismatch: "
                        << a.alignment << " != " << alignment << std::endl;
                }

                assert(a.size == size && a.alignment == alignment);
                found = true;
                allocations_.erase(i);
                break;
            }
        }

        if (!found)
        {
            std::cout << "didn't find allocation " << p << std::endl;
        }

        return upstream_->deallocate(p, size, alignment);
    }

    bool do_is_equal(memory_resource const& rhs) const noexcept override
    {
        return this == &rhs;
    }

    memory_resource* upstream_;

    struct Allocation
    {
        void* p;
        std::size_t size;
        std::size_t alignment;
    };

    std::vector<Allocation> allocations_;
    std::size_t allocationCount_ = 0;
    std::size_t totalAllocation_ = 0;
};

TEST(pmr, vectorOfStringsUsesResource)
{
    auto tr = TraceResource(new_delete_resource());
    auto& r = tr;

    std::vector<std::string, polymorphic_allocator<std::string>> v(&r);

    for (int i = 0; i < 4096; ++i)
    {
        v.push_back("test");
    }

    for (auto const& s : v)
    {
        EXPECT_EQ("test", s);
    }
}

TEST(pmr, copyConstructionKeepsSourceResource)
{
    auto tr = TraceResource(new_delete_resource());

    vv a(&tr);
    a.push_back(1);

    vv b(a);

    EXPECT_EQ(&tr, b.get_allocator().resource());
    EXPECT_EQ(a, b);
}

TEST(pmr, copyAssignmentPropagatesResource)
{
    auto tr1 = TraceResource(new_delete_resource());
    auto tr2 = TraceResource(new_delete_resource());

    vv a(&tr1);
    a.push_back(1);

    vv b(&tr2);
    b.push_back(2);

    b = a;

    EXPECT_EQ(&tr1, b.get_allocator().resource());
    EXPECT_EQ(a, b);
}

TEST(pmr, moveAssignmentAcrossResourcesStealsBuffer)
{
    auto tr1 = TraceResource(new_delete_resource());
    auto tr2 = TraceResource(new_delete_resource());

    vv a(&tr1);
    a.push_back(1);
    int const* data = a.data();

    vv b(&tr2);
    b.push_back(2);

    b = std::move(a);

    EXPECT_EQ(&tr1, b.get_allocator().resource());
    EXPECT_EQ(data, b.data());
}

TEST(pmr, swapAcrossResourcesSwapsResources)
{
    auto tr1 = TraceResource(new_delete_resource());
    auto tr2 = TraceResource(new_delete_resource());

    vv a(&tr1);
    a.push_back(1);
    int const* dataA = a.data();

    vv b(&tr2);
    b.push_back(2);
    int const* dataB = b.data();

    std::swap(a, b);

    EXPECT_EQ(&tr2, a.get_allocator().resource());
    EXPECT_EQ(&tr1, b.get_allocator().resource());
    EXPECT_EQ(dataB, a.data());
    EXPECT_EQ(dataA, b.data());
}

TEST(pmr, heapCopyKeepsSourceResource)
{
    auto tr = TraceResource(new_delete_resource());

    auto a = make_heap<std::string>(&tr, "test");
    auto b = a;

    EXPECT_EQ(&tr, b.resource());
    EXPECT_EQ("test", *b);
    EXPECT_EQ(2u, tr.getAllocationCount());
}

TEST(pmr, makeUniqueAllocatesFromResource)
{
    auto tr = TraceResource(new_delete_resource());

    auto p = pmr::make_unique<std::string>(&tr, "test");

    EXPECT_EQ(&tr, p.get_deleter().resource());
    EXPECT_EQ("test", *p);
    EXPECT_EQ(1u, tr.getAllocationCount());
}

TEST(pmr, makeSharedAllocatesFromResource)
{
    auto tr = TraceResource(new_delete_resource());

    auto p = pmr::make_shared<std::string>(&tr, "test");

    EXPECT_EQ("test", *p);
    EXPECT_EQ(1u, tr.getAllocationCount());
}

TEST(pmr, statisticsResourceCountsAllocations)
{
    std::size_t const smallSize = 16u;
    std::size_t const largeSize = 64u;
    std::size_t const alignment = alignof(std::max_align_t);

    statistics_resource stats(new_delete_resource());

    void* small = stats.allocate(smallSize, alignment);
    void* large = stats.allocate(largeSize, alignment);

    EXPECT_EQ(smallSize + largeSize, stats.bytes_allocated());
    EXPECT_EQ(2u, stats.allocation_count());

    stats.deallocate(large, largeSize, alignment);
    void* again = stats.allocate(smallSize, alignment);

    EXPECT_EQ(smallSize + smallSize, stats.bytes_allocated());
    EXPECT_EQ(2u, stats.allocation_count());
    EXPECT_EQ(
            smallSize + largeSize,
            stats.maximum_concurrent_bytes_allocated());
    EXPECT_EQ(
            smallSize + largeSize + smallSize,
            stats.total_bytes_allocated());
    EXPECT_EQ(3u, stats.total_allocation_count());

    stats.deallocate(again, smallSize, alignment);
    stats.deallocate(small, smallSize, alignment);

    EXPECT_EQ(0u, stats.bytes_allocated());
    EXPECT_EQ(0u, stats.allocation_count());
    EXPECT_EQ(3u, stats.total_allocation_count());
}

TEST(pmr, statisticsResourceForwardsToUpstream)
{
    std::size_t const size = 24u;
    std::size_t const alignment = 2u * alignof(std::max_align_t);

    auto tr = TraceResource(new_delete_resource());
    statistics_resource stats(&tr);

    void* p = stats.allocate(size, alignment);

    EXPECT_EQ(0u, reinterpret_cast<std::uintptr_t>(p) % alignment);
    EXPECT_EQ(1u, tr.getAllocationCount());
    EXPECT_EQ(size, tr.getTotalAllocation());

    stats.deallocate(p, size, alignment);

    EXPECT_TRUE(stats.is_equal(stats));
    EXPECT_FALSE(stats.is_equal(tr));
}

TEST(pmr, statisticsResourceBacksVector)
{
    std::size_t const count = 100u;

    statistics_resource stats(new_delete_resource());

    {
        vv v(&stats);
        std::size_t const emptyCount = stats.allocation_count();
        std::size_t const emptyBytes = stats.bytes_allocated();

        v.reserve(count);

        EXPECT_EQ(&stats, v.get_allocator().resource());
        EXPECT_EQ(emptyCount + 1u, stats.allocation_count());
        EXPECT_EQ(
                emptyBytes + count * sizeof(int),
                stats.bytes_allocated());
    }

    EXPECT_EQ(0u, stats.bytes_allocated());
    EXPECT_EQ(0u, stats.allocation_count());
}
