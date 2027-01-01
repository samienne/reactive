#include <pmr/statistics_resource.h>

#include <algorithm>

namespace pmr
{
    statistics_resource::statistics_resource(memory_resource* upstream) :
        upstream_(upstream)
    {
    }

    std::size_t statistics_resource::maximum_concurrent_bytes_allocated() const
    {
        return maximumConcurrentBytesAllocated_;
    }

    std::size_t statistics_resource::bytes_allocated() const
    {
        return bytesAllocated_;
    }

    std::size_t statistics_resource::allocation_count() const
    {
        return allocationCount_;
    }

    std::size_t statistics_resource::total_bytes_allocated() const
    {
        return totalBytesAllocated_;
    }

    std::size_t statistics_resource::total_allocation_count() const
    {
        return totalAllocationCount_;
    }

    void* statistics_resource::do_allocate(
            std::size_t size,
            std::size_t alignment)
    {
        void* p = upstream_->allocate(size, alignment);

        bytesAllocated_ += size;
        allocationCount_ += 1;
        totalBytesAllocated_ += size;
        totalAllocationCount_ += 1;

        maximumConcurrentBytesAllocated_ = std::max(
                maximumConcurrentBytesAllocated_,
                bytesAllocated_);

        return p;
    }

    void statistics_resource::do_deallocate(
            void* p,
            std::size_t size,
            std::size_t alignment)
    {
        upstream_->deallocate(p, size, alignment);

        bytesAllocated_ -= size;
        allocationCount_ -= 1;
    }

    bool statistics_resource::do_is_equal(
            memory_resource const& rhs) const noexcept
    {
        return this == &rhs;
    }
} // namespace pmr
