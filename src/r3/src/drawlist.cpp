#include "r3/drawlist.h"

#include <algorithm>
#include <numeric>
#include <utility>

namespace r3
{

void DrawList::add(DrawItem item)
{
    items_.push_back(std::move(item));
}

void DrawList::sort()
{
    std::vector<size_t> order(items_.size());
    std::iota(order.begin(), order.end(), size_t(0));

    // Sorting indices keeps the over-aligned items out of stable_sort's
    // temporary buffer, which MSVC's library rejects.
    std::stable_sort(
            order.begin(),
            order.end(),
            [this](size_t i, size_t j)
            {
                DrawItem const& a = items_[i];
                DrawItem const& b = items_[j];
                bool const blendedA = a.material->isBlended();
                bool const blendedB = b.material->isBlended();
                if (blendedA != blendedB)
                {
                    return blendedB;
                }

                return blendedA
                    ? a.sortKey > b.sortKey
                    : a.sortKey < b.sortKey;
            });

    std::vector<DrawItem> sorted;
    sorted.reserve(items_.size());
    for (size_t i : order)
    {
        sorted.push_back(std::move(items_[i]));
    }
    items_ = std::move(sorted);
}

void DrawList::clear()
{
    items_.clear();
}

std::vector<DrawItem> const& DrawList::getItems() const
{
    return items_;
}

} // namespace r3
