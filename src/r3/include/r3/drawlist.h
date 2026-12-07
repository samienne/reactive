#pragma once

#include "material.h"
#include "mesh.h"

#include "r3visibility.h"

#include <ase/matrix.h>
#include <ase/vector.h>

#include <memory>
#include <vector>

namespace r3
{
    /**
     * @brief The per-object values a material reads from its `item` block.
     *
     * @c color is linear; @c params means what the material says.
     */
    struct ObjectData
    {
        ase::Matrix4f model = ase::Matrix4f::Identity();
        ase::Vector4f color = ase::Vector4f(1.0f, 1.0f, 1.0f, 1.0f);
        ase::Vector4f params = ase::Vector4f::Zero();
    };

    /**
     * @brief One object to draw: a mesh with a material and its values.
     *
     * @c sortKey is the object's distance from the eye.
     */
    struct DrawItem
    {
        std::shared_ptr<Mesh const> mesh;
        std::shared_ptr<Material const> material;
        ObjectData object;
        float sortKey = 0.0f;
    };

    /**
     * @brief The items providers emit for one pass.
     */
    class R3_EXPORT DrawList
    {
    public:
        void add(DrawItem item);

        /**
         * @brief Puts opaque items first, nearest first, then blended
         * items, farthest first. Equal items keep their order.
         */
        void sort();

        void clear();
        std::vector<DrawItem> const& getItems() const;

    private:
        std::vector<DrawItem> items_;
    };
} // namespace r3
