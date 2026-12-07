#include "drawsort.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace ase
{

namespace
{
    bool isFarther(float z1, float z2)
    {
        if (std::isnan(z2))
        {
            return false;
        }

        return std::isnan(z1) || z1 > z2;
    }
} // anonymous namespace

std::vector<size_t> const& DrawSort::sort(std::vector<DrawKey> const& keys)
{
    size_t const count = keys.size();

    targets_.clear();
    groups_.resize(count);
    for (size_t i = 0; i < count; ++i)
    {
        auto const found = std::find(
                targets_.begin(),
                targets_.end(),
                keys[i].target);
        groups_[i] = static_cast<size_t>(found - targets_.begin());
        if (found == targets_.end())
        {
            targets_.push_back(keys[i].target);
        }
    }

    order_.resize(count);
    std::iota(order_.begin(), order_.end(), size_t(0));
    std::stable_sort(
            order_.begin(),
            order_.end(),
            [this, &keys](size_t i, size_t j)
            {
                if (groups_[i] != groups_[j])
                {
                    return groups_[i] < groups_[j];
                }

                if (keys[i].blend != keys[j].blend)
                {
                    return keys[j].blend;
                }

                return keys[i].blend && isFarther(keys[i].z, keys[j].z);
            });

    targets_.clear();
    return order_;
}

} // namespace ase
