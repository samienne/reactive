#pragma once

#include "drawlist.h"
#include "source.h"
#include "view.h"

#include "r3visibility.h"

#include <memory>
#include <vector>

namespace r3
{
    /**
     * @brief Emits the draw items of some content for a view at a time.
     *
     * A provider only adds items; it never talks to the GPU. Passes share
     * providers, so emit() may run several times per frame with different
     * views.
     */
    class R3_EXPORT Provider
    {
    public:
        virtual ~Provider();

        virtual void emit(
                DrawList& list,
                View const& view,
                Time time) const = 0;
    };

    using ProviderList = std::vector<std::shared_ptr<Provider const>>;

    /**
     * @brief The items all of @p providers emit for @p view at @p time, in
     * provider order.
     */
    R3_EXPORT DrawList collect(
            ProviderList const& providers,
            View const& view,
            Time time);
} // namespace r3
