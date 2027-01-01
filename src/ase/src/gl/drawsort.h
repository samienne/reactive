#pragma once

#include <algorithm>
#include <cmath>
#include <iterator>
#include <vector>

namespace ase
{
    struct DrawKey
    {
        /**
         * @brief Identity of the framebuffer the draw renders into.
         *
         * Only compared for equality, never dereferenced or ordered.
         */
        void const* target;
        bool blend;
        float z;
    };

    /**
     * @brief Sorts a run of draws into the order in which to issue them.
     *
     * Draws are grouped by target in order of first appearance, opaque
     * before blended within a target, and blended back to front by `z`
     * (a larger `z` is farther; NaN is farthest). The sort is stable, so
     * opaque draws and `z` ties keep their order. `key` maps an element to
     * its DrawKey.
     */
    template <typename TIterator, typename TKey>
    void sortDraws(TIterator begin, TIterator end, TKey key)
    {
        if (std::distance(begin, end) < 2)
        {
            return;
        }

        std::vector<void const*> targets;
        for (auto i = begin; i != end; ++i)
        {
            void const* const target = key(*i).target;
            if (std::find(targets.begin(), targets.end(), target)
                    == targets.end())
            {
                targets.push_back(target);
            }
        }

        auto group = [&targets](void const* target)
        {
            return std::find(targets.begin(), targets.end(), target);
        };

        auto isFarther = [](float z1, float z2)
        {
            if (std::isnan(z2))
            {
                return false;
            }

            return std::isnan(z1) || z1 > z2;
        };

        using Element = typename std::iterator_traits<TIterator>::value_type;
        std::stable_sort(
                begin,
                end,
                [&key, &group, &isFarther](Element const& a, Element const& b)
                {
                    DrawKey const keyA = key(a);
                    DrawKey const keyB = key(b);

                    if (keyA.target != keyB.target)
                    {
                        return group(keyA.target) < group(keyB.target);
                    }

                    if (keyA.blend != keyB.blend)
                    {
                        return keyB.blend;
                    }

                    return keyA.blend && isFarther(keyA.z, keyB.z);
                });
    }
} // namespace ase
