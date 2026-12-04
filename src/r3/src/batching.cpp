#include "batching.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <utility>

namespace r3
{

namespace
{
    using Key = std::pair<Mesh const*, Material const*>;

    Key keyOf(DrawItem const& item)
    {
        return { item.mesh.get(), item.material.get() };
    }
} // anonymous namespace

std::vector<Chunk> makeChunks(DrawList const& sorted, size_t maxInstances)
{
    auto const& items = sorted.getItems();
    std::vector<Chunk> chunks;
    std::map<Key, size_t> openOpaque;
    std::optional<size_t> blendedRun;
    std::optional<float> lastBlendedZ;

    for (size_t i = 0; i < items.size(); ++i)
    {
        DrawItem const& item = items[i];
        Key const key = keyOf(item);
        bool const blended = item.material->isBlended();

        std::optional<size_t> open;
        if (blended && blendedRun)
        {
            open = blendedRun;
        }
        else if (!blended)
        {
            blendedRun.reset();
            auto const found = openOpaque.find(key);
            if (found != openOpaque.end())
            {
                open = found->second;
            }
        }

        bool const fits = open
            && keyOf(items[chunks[*open].items.front()]) == key
            && chunks[*open].items.size() < maxInstances;
        if (fits)
        {
            Chunk& chunk = chunks[*open];
            chunk.items.push_back(i);
            if (!blended)
            {
                chunk.z = std::min(chunk.z, item.sortKey);
            }
            continue;
        }

        float z = item.sortKey;
        if (blended && lastBlendedZ && z >= *lastBlendedZ)
        {
            z = std::nextafter(
                    *lastBlendedZ,
                    -std::numeric_limits<float>::infinity());
        }
        chunks.push_back(Chunk{ { i }, z });
        if (blended)
        {
            blendedRun = chunks.size() - 1;
            lastBlendedZ = z;
        }
        else
        {
            openOpaque[key] = chunks.size() - 1;
        }
    }

    return chunks;
}

} // namespace r3
