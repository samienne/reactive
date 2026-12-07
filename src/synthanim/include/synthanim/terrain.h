#pragma once

#include "model.h"

namespace synthanim
{
    /**
     * @brief An axis-aligned solid box.
     */
    struct Box
    {
        Vec2 min;
        Vec2 max;
    };

    /**
     * @brief A flat floor plus solid boxes.
     */
    struct Terrain
    {
        double floorHeight;
        int boxCount;
        std::array<Box, kMaxBoxes> boxes;
    };

    /**
     * @brief The terrain near a point.
     *
     * Penetration depth (positive inside the terrain) and the outward unit
     * normal of the surface the point is closest to.
     */
    struct TerrainHit
    {
        double depth;
        Vec2 normal;
    };

    /**
     * @brief A flat floor at the given height with no boxes.
     */
    Terrain flatTerrain(double floorHeight = 0.0);

    /**
     * @brief The contact query for a point in world space.
     *
     * Inside a box, the box face of least penetration wins; otherwise the
     * floor answers, with a negative depth above it.
     */
    TerrainHit queryTerrain(Terrain const& terrain, Vec2 p);
} // namespace synthanim
