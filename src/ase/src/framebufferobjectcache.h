#pragma once

#include <ase/attachmentframebuffer.h>

#include <btl/uniqueid.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <unordered_map>

namespace ase
{
    /**
     * @brief Backend framebuffer objects built from attachment
     * descriptions, one per framebuffer.
     *
     * `create` takes an `AttachmentFramebuffer::Snapshot const&` and returns
     * a handle; `destroy` takes a handle. A cache is used from one thread.
     */
    template <typename Handle>
    class FramebufferObjectCache
    {
    public:
        /**
         * @brief The handle for the framebuffer's current attachments.
         *
         * Builds one when there is none, and destroys and rebuilds it when
         * the attachments have changed since it was built.
         */
        template <typename Create, typename Destroy>
        Handle get(AttachmentFramebuffer const& framebuffer,
            Create&& create,
            Destroy&& destroy)
        {
            btl::UniqueId const id = framebuffer.getId();
            auto i = entries_.find(id);
            if (i != entries_.end())
            {
                if (i->second.generation == framebuffer.getGeneration())
                    return i->second.handle;

                destroy(i->second.handle);
                entries_.erase(i);
            }

            AttachmentFramebuffer::Snapshot const snapshot =
                framebuffer.snapshot();
            Handle handle = create(snapshot);
            entries_.emplace(id,
                Entry{ framebuffer.weak_from_this(),
                    framebuffer.getGenerationCounter(),
                    snapshot.generation,
                    handle });
            return handle;
        }

        /**
         * @brief Destroys the handles of framebuffers that no longer exist
         * or whose attachments have changed since the handle was built.
         */
        template <typename Destroy>
        void sweep(Destroy&& destroy)
        {
            for (auto i = entries_.begin(); i != entries_.end();)
            {
                Entry const& entry = i->second;
                if (entry.owner.expired()
                        || entry.counter->load(std::memory_order_acquire)
                            != entry.generation)
                {
                    destroy(i->second.handle);
                    i = entries_.erase(i);
                }
                else
                {
                    ++i;
                }
            }
        }

        /**
         * @brief Destroys every handle.
         */
        template <typename Destroy>
        void clear(Destroy&& destroy)
        {
            for (auto& entry : entries_)
                destroy(entry.second.handle);
            entries_.clear();
        }

        size_t size() const noexcept
        {
            return entries_.size();
        }

        bool empty() const noexcept
        {
            return entries_.empty();
        }

    private:
        struct Entry
        {
            std::weak_ptr<AttachmentFramebuffer const> owner;
            std::shared_ptr<std::atomic<uint64_t> const> counter;
            uint64_t generation;
            Handle handle;
        };

        std::unordered_map<btl::UniqueId, Entry> entries_;
    };
} // namespace ase
