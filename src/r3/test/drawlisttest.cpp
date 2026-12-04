#include <r3/boxes.h>
#include <r3/drawlist.h>
#include <r3/ground.h>
#include <r3/material.h>
#include <r3/mesh.h>
#include <r3/provider.h>

#include <gtest/gtest.h>

#include <memory>
#include <vector>

using namespace r3;

namespace
{
    DrawItem makeItem(std::shared_ptr<Material const> material, float key)
    {
        DrawItem item;
        item.mesh = cubeMesh();
        item.material = std::move(material);
        item.sortKey = key;
        return item;
    }

    std::vector<float> keys(DrawList const& list)
    {
        std::vector<float> result;
        for (auto const& item : list.getItems())
        {
            result.push_back(item.sortKey);
        }
        return result;
    }
} // anonymous namespace

TEST(R3DrawList, sortPutsOpaqueNearFirstThenBlendedFarFirst)
{
    auto const blended = std::make_shared<Material const>(
            "",
            "",
            ase::CullMode::None,
            true);

    DrawList list;
    list.add(makeItem(blended, 1.0f));
    list.add(makeItem(litMaterial(), 5.0f));
    list.add(makeItem(blended, 7.0f));
    list.add(makeItem(litMaterial(), 2.0f));

    list.sort();

    EXPECT_EQ((std::vector<float>{ 2.0f, 5.0f, 7.0f, 1.0f }), keys(list));
    EXPECT_FALSE(list.getItems()[1].material->isBlended());
    EXPECT_TRUE(list.getItems()[2].material->isBlended());
}

TEST(R3DrawList, boxesEmitOneItemPerBox)
{
    Box a;
    a.center = ase::Vector3f(1.0f, 2.0f, 3.0f);
    a.size = ase::Vector3f(2.0f, 4.0f, 6.0f);
    Box b;
    b.color = ase::Vector3f(1.0f, 0.0f, 0.0f);

    View view;
    view.eye = ase::Vector3f(1.0f, 2.0f, 13.0f);

    DrawList const list = collect(
            { boxes(constant(std::vector<Box>{ a, b })) },
            view,
            Time(0));

    ASSERT_EQ(2u, list.getItems().size());

    DrawItem const& first = list.getItems()[0];
    ase::Vector4f const corner = first.object.model
        * ase::Vector4f(0.5f, 0.5f, 0.5f, 1.0f);
    EXPECT_TRUE(corner.isApprox(ase::Vector4f(2.0f, 4.0f, 6.0f, 1.0f)));
    EXPECT_FLOAT_EQ(10.0f, first.sortKey);
    EXPECT_EQ(litMaterial(), first.material);
    EXPECT_EQ(cubeMesh(), first.mesh);

    EXPECT_TRUE(list.getItems()[1].object.color.isApprox(
                ase::Vector4f(1.0f, 0.0f, 0.0f, 1.0f)));
}

TEST(R3DrawList, groundEmitsGridQuad)
{
    Ground ground;
    ground.extent = 10.0f;
    ground.cellSize = 2.0f;

    DrawList const list = collect(
            { r3::ground(constant(ground)) },
            View(),
            Time(0));

    ASSERT_EQ(1u, list.getItems().size());
    DrawItem const& item = list.getItems()[0];
    EXPECT_EQ(gridMaterial(), item.material);
    EXPECT_FLOAT_EQ(2.0f, item.object.params.w());
    ase::Vector4f const corner = item.object.model
        * ase::Vector4f(0.5f, 0.0f, 0.5f, 1.0f);
    EXPECT_TRUE(corner.isApprox(ase::Vector4f(10.0f, 0.0f, 10.0f, 1.0f)));
}

TEST(R3DrawList, cubeFacesWindCounterclockwiseFromOutside)
{
    auto const mesh = cubeMesh();
    auto const& v = mesh->getVertices();
    auto const& indices = mesh->getIndices();
    ASSERT_EQ(36u, indices.size());

    auto attribute = [&v](uint32_t index, int offset)
    {
        return ase::Vector3f(
                v[index * 6 + offset],
                v[index * 6 + offset + 1],
                v[index * 6 + offset + 2]);
    };

    for (size_t i = 0; i < indices.size(); i += 3)
    {
        ase::Vector3f const p0 = attribute(indices[i], 0);
        ase::Vector3f const n = attribute(indices[i], 3);
        ase::Vector3f const cross = (attribute(indices[i + 1], 0) - p0)
            .cross(attribute(indices[i + 2], 0) - p0);

        EXPECT_GT(cross.dot(n), 0.0f);
        EXPECT_FLOAT_EQ(0.5f, p0.dot(n));
    }
}
