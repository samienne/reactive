#include <synthanim/terrain.h>

namespace synthanim
{
    Terrain flatTerrain(double floorHeight)
    {
        Terrain terrain{};
        terrain.floorHeight = floorHeight;
        return terrain;
    }

    TerrainHit queryTerrain(Terrain const& terrain, Vec2 p)
    {
        for (int i = 0; i < terrain.boxCount; ++i)
        {
            Box const& box = terrain.boxes[i];
            if (p.x <= box.min.x || p.x >= box.max.x || p.y <= box.min.y
                || p.y >= box.max.y)
            {
                continue;
            }

            TerrainHit hit = { box.max.y - p.y, { 0.0, 1.0 } };
            if (p.y - box.min.y < hit.depth)
                hit = { p.y - box.min.y, { 0.0, -1.0 } };
            if (box.max.x - p.x < hit.depth)
                hit = { box.max.x - p.x, { 1.0, 0.0 } };
            if (p.x - box.min.x < hit.depth)
                hit = { p.x - box.min.x, { -1.0, 0.0 } };
            return hit;
        }

        return { terrain.floorHeight - p.y, { 0.0, 1.0 } };
    }
} // namespace synthanim
