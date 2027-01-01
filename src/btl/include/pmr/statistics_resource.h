#pragma once

#include "memory_resource.h"

#include <cstddef>

namespace pmr
{
    /** Counts the allocations made through it.
     *
     * Every allocation and deallocation is forwarded to the upstream resource
     * with its size and alignment unchanged. The current counters drop on
     * deallocation; the total and maximum counters only grow.
     */
    class statistics_resource : public memory_resource
    {
    public:
        explicit statistics_resource(memory_resource* upstream);

        std::size_t maximum_concurrent_bytes_allocated() const;
        std::size_t bytes_allocated() const;
        std::size_t allocation_count() const;
        std::size_t total_bytes_allocated() const;
        std::size_t total_allocation_count() const;

    private:
        void* do_allocate(std::size_t size, std::size_t alignment) override;
        void do_deallocate(
                void* p,
                std::size_t size,
                std::size_t alignment) override;
        bool do_is_equal(memory_resource const& rhs) const noexcept override;

        memory_resource* upstream_;

        std::size_t maximumConcurrentBytesAllocated_ = 0u;
        std::size_t bytesAllocated_ = 0u;
        std::size_t allocationCount_ = 0u;
        std::size_t totalBytesAllocated_ = 0u;
        std::size_t totalAllocationCount_ = 0u;
    };
} // namespace pmr
