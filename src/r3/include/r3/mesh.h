#pragma once

#include "r3visibility.h"

#include <ase/namedvertexspec.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace r3
{
    /**
     * @brief Immutable vertex data, with optional 32-bit indices.
     *
     * @p layout names the attributes as the material's vertex shader reads
     * them. Without indices, the vertices are drawn in order.
     */
    class R3_EXPORT Mesh
    {
    public:
        Mesh(
                std::vector<float> vertices,
                ase::NamedVertexSpec layout,
                std::vector<uint32_t> indices = {});

        std::vector<float> const& getVertices() const;
        ase::NamedVertexSpec const& getLayout() const;
        std::vector<uint32_t> const& getIndices() const;

    private:
        std::vector<float> vertices_;
        ase::NamedVertexSpec layout_;
        std::vector<uint32_t> indices_;
    };

    /**
     * @brief A cube of side 1 centred on the origin.
     *
     * It has `position` and outward `normal` attributes. Returns the same
     * instance on every call.
     */
    R3_EXPORT std::shared_ptr<Mesh const> cubeMesh();

    /**
     * @brief A box from x = 0 to 1 with y and z from -0.5 to 0.5.
     *
     * It has `position` and outward `normal` attributes, like cubeMesh().
     * Returns the same instance on every call.
     */
    R3_EXPORT std::shared_ptr<Mesh const> boneMesh();

    /**
     * @brief A square of side 1 in the xz plane centred on the origin,
     * facing +y.
     *
     * It has `position` and `normal` attributes. Returns the same instance
     * on every call.
     */
    R3_EXPORT std::shared_ptr<Mesh const> quadMesh();

    /**
     * @brief An octahedron with its corners 0.5 from the origin on each
     * axis.
     *
     * It has `position` and flat outward `normal` attributes. Returns the
     * same instance on every call.
     */
    R3_EXPORT std::shared_ptr<Mesh const> markerMesh();
} // namespace r3
