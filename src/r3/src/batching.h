#pragma once

#include "r3/drawlist.h"

#include <cstddef>
#include <vector>

namespace r3
{
    /**
     * @brief Items drawn by one instanced draw.
     *
     * All have the same mesh and material. @c items index the draw list in
     * instance order; @c z is the draw's `ase` z.
     */
    struct Chunk
    {
        std::vector<size_t> items;
        float z = 0.0f;
    };

    /**
     * @brief Groups the items of a sorted draw list into chunks of at most
     * @p maxInstances.
     *
     * Opaque items group by mesh and material, chunks in the order their
     * first item comes. Blended items group only in runs of consecutive
     * items, so their order is kept. An opaque chunk's z is its smallest
     * sort key. A blended chunk's is its first item's, moved below the
     * previous blended chunk's when not already below it, so the far-first
     * sort of blended draws keeps the chunks in list order.
     */
    std::vector<Chunk> makeChunks(DrawList const& sorted, size_t maxInstances);
} // namespace r3
