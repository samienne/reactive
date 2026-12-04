#pragma once

#include <cstddef>
#include <vector>

namespace ase
{
    struct DrawKey
    {
        void const* target;
        bool blend;
        float z;
    };

    class DrawSort
    {
    public:
        /**
         * @brief The order in which to issue a run of draws.
         *
         * Draws are grouped by target in order of first appearance, opaque
         * before blended within a target, and blended back to front by `z`
         * (a larger `z` is farther; NaN is farthest). The sort is stable, so
         * opaque draws and `z` ties keep their order in `keys`.
         */
        std::vector<size_t> const& sort(std::vector<DrawKey> const& keys);

    private:
        std::vector<void const*> targets_;
        std::vector<size_t> groups_;
        std::vector<size_t> order_;
    };
} // namespace ase
