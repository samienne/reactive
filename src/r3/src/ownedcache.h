#pragma once

#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace r3
{
    /**
     * @brief Values made for shared objects, keyed by the object's address.
     *
     * Each entry holds its object, so the address cannot be reused while
     * the entry exists. evictUnshared() drops the entries nobody else holds.
     */
    template <class T, class Value>
    class OwnedCache
    {
    public:
        Value* find(T const* key)
        {
            auto i = entries_.find(key);
            return i == entries_.end() ? nullptr : &i->second.value;
        }

        Value& insert(std::shared_ptr<T const> owner, Value value)
        {
            T const* key = owner.get();
            return entries_.emplace(
                    key,
                    Entry{ std::move(owner), std::move(value) })
                .first->second.value;
        }

        /**
         * @brief Erases the entries whose object only this cache holds.
         *
         * Returns the erased keys.
         */
        std::vector<T const*> evictUnshared()
        {
            std::vector<T const*> evicted;
            for (auto i = entries_.begin(); i != entries_.end();)
            {
                if (i->second.owner.use_count() == 1)
                {
                    evicted.push_back(i->first);
                    i = entries_.erase(i);
                }
                else
                {
                    ++i;
                }
            }
            return evicted;
        }

        void clear()
        {
            entries_.clear();
        }

        size_t size() const
        {
            return entries_.size();
        }

    private:
        struct Entry
        {
            std::shared_ptr<T const> owner;
            Value value;
        };

        std::map<T const*, Entry> entries_;
    };
} // namespace r3
