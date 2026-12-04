#include "r3/mesh.h"

#include <ase/vector.h>

#include <utility>

namespace r3
{

namespace
{
    struct Face
    {
        float normal[3];
        float u[3];
        float v[3];
    };

    ase::NamedVertexSpec positionNormalLayout()
    {
        ase::NamedVertexSpec layout;
        layout.add("position", 3, ase::TypeFloat, false)
            .add("normal", 3, ase::TypeFloat, false);
        return layout;
    }

    // Each face has u x v = normal, so its corners wind counterclockwise
    // seen from outside.
    void appendFace(
            std::vector<float>& vertices,
            std::vector<uint32_t>& indices,
            Face const& face,
            float offset)
    {
        float const corners[4][2] = {
            { -0.5f, -0.5f }, { 0.5f, -0.5f }, { 0.5f, 0.5f }, { -0.5f, 0.5f },
        };

        auto const base = static_cast<uint32_t>(vertices.size() / 6);
        for (auto const& c : corners)
        {
            for (int i = 0; i < 3; ++i)
            {
                vertices.push_back(face.normal[i] * offset
                        + c[0] * face.u[i]
                        + c[1] * face.v[i]);
            }
            vertices.insert(vertices.end(), face.normal, face.normal + 3);
        }

        indices.insert(
                indices.end(),
                { base, base + 1, base + 2, base, base + 2, base + 3 });
    }

    std::shared_ptr<Mesh const> boxMesh(float shiftX)
    {
        Face const faces[6] = {
            { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } },
            { { -1, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 } },
            { { 0, 1, 0 }, { 0, 0, 1 }, { 1, 0, 0 } },
            { { 0, -1, 0 }, { 1, 0, 0 }, { 0, 0, 1 } },
            { { 0, 0, 1 }, { 1, 0, 0 }, { 0, 1, 0 } },
            { { 0, 0, -1 }, { 0, 1, 0 }, { 1, 0, 0 } },
        };

        std::vector<float> vertices;
        std::vector<uint32_t> indices;
        for (auto const& face : faces)
        {
            appendFace(vertices, indices, face, 0.5f);
        }
        for (size_t i = 0; i < vertices.size(); i += 6)
        {
            vertices[i] += shiftX;
        }

        return std::make_shared<Mesh const>(
                std::move(vertices),
                positionNormalLayout(),
                std::move(indices));
    }
} // anonymous namespace

Mesh::Mesh(
        std::vector<float> vertices,
        ase::NamedVertexSpec layout,
        std::vector<uint32_t> indices) :
    vertices_(std::move(vertices)),
    layout_(std::move(layout)),
    indices_(std::move(indices))
{
}

std::vector<float> const& Mesh::getVertices() const
{
    return vertices_;
}

ase::NamedVertexSpec const& Mesh::getLayout() const
{
    return layout_;
}

std::vector<uint32_t> const& Mesh::getIndices() const
{
    return indices_;
}

std::shared_ptr<Mesh const> cubeMesh()
{
    static std::shared_ptr<Mesh const> const mesh = boxMesh(0.0f);
    return mesh;
}

std::shared_ptr<Mesh const> boneMesh()
{
    static std::shared_ptr<Mesh const> const mesh = boxMesh(0.5f);
    return mesh;
}

std::shared_ptr<Mesh const> quadMesh()
{
    static std::shared_ptr<Mesh const> const mesh = []()
    {
        std::vector<float> vertices;
        std::vector<uint32_t> indices;
        Face const up = { { 0, 1, 0 }, { 0, 0, 1 }, { 1, 0, 0 } };
        appendFace(vertices, indices, up, 0.0f);

        return std::make_shared<Mesh const>(
                std::move(vertices),
                positionNormalLayout(),
                std::move(indices));
    }();

    return mesh;
}

std::shared_ptr<Mesh const> markerMesh()
{
    static std::shared_ptr<Mesh const> const mesh = []()
    {
        float const inverseRoot3 = 0.57735027f;
        std::vector<float> vertices;
        for (int face = 0; face < 8; ++face)
        {
            ase::Vector3f const sign(
                    face & 1 ? -1.0f : 1.0f,
                    face & 2 ? -1.0f : 1.0f,
                    face & 4 ? -1.0f : 1.0f);
            ase::Vector3f corners[3] = {
                ase::Vector3f(0.5f * sign.x(), 0.0f, 0.0f),
                ase::Vector3f(0.0f, 0.5f * sign.y(), 0.0f),
                ase::Vector3f(0.0f, 0.0f, 0.5f * sign.z()),
            };
            if (sign.prod() < 0.0f)
            {
                std::swap(corners[1], corners[2]);
            }
            ase::Vector3f const normal = inverseRoot3 * sign;
            for (auto const& corner : corners)
            {
                vertices.insert(
                        vertices.end(),
                        { corner.x(), corner.y(), corner.z() });
                vertices.insert(
                        vertices.end(),
                        { normal.x(), normal.y(), normal.z() });
            }
        }

        return std::make_shared<Mesh const>(
                std::move(vertices),
                positionNormalLayout());
    }();

    return mesh;
}

} // namespace r3
