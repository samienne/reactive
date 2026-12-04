#include "batching.h"

#include <r3/drawlist.h>
#include <r3/material.h>
#include <r3/mesh.h>

#include <gtest/gtest.h>

#include <memory>
#include <vector>

using namespace r3;

namespace
{
    std::shared_ptr<Material const> material(bool blended)
    {
        return std::make_shared<Material const>(
                "",
                "",
                ase::CullMode::None,
                blended);
    }

    DrawItem item(
            std::shared_ptr<Mesh const> mesh,
            std::shared_ptr<Material const> material,
            float sortKey)
    {
        DrawItem item;
        item.mesh = std::move(mesh);
        item.material = std::move(material);
        item.sortKey = sortKey;
        return item;
    }

    std::vector<size_t> sizes(std::vector<Chunk> const& chunks)
    {
        std::vector<size_t> result;
        for (Chunk const& chunk : chunks)
        {
            result.push_back(chunk.items.size());
        }
        return result;
    }
} // anonymous namespace

TEST(Batching, splitsLargeGroups)
{
    auto const opaque = material(false);
    DrawList list;
    for (int i = 0; i < 200; ++i)
    {
        list.add(item(cubeMesh(), opaque, 1.0f + i));
    }

    auto const chunks = makeChunks(list, 96);

    EXPECT_EQ((std::vector<size_t>{ 96, 96, 8 }), sizes(chunks));
    EXPECT_EQ(0u, chunks[0].items.front());
    EXPECT_EQ(95u, chunks[0].items.back());
    EXPECT_EQ(96u, chunks[1].items.front());
    EXPECT_EQ(199u, chunks[2].items.back());
    EXPECT_EQ(1.0f, chunks[0].z);
    EXPECT_EQ(97.0f, chunks[1].z);
}

TEST(Batching, groupsInterleavedOpaqueItems)
{
    auto const opaque = material(false);
    DrawList list;
    list.add(item(cubeMesh(), opaque, 1.0f));
    list.add(item(quadMesh(), opaque, 2.0f));
    list.add(item(cubeMesh(), opaque, 3.0f));
    list.add(item(quadMesh(), opaque, 4.0f));
    list.add(item(cubeMesh(), material(false), 5.0f));

    auto const chunks = makeChunks(list, 96);

    ASSERT_EQ(3u, chunks.size());
    EXPECT_EQ((std::vector<size_t>{ 0, 2 }), chunks[0].items);
    EXPECT_EQ((std::vector<size_t>{ 1, 3 }), chunks[1].items);
    EXPECT_EQ((std::vector<size_t>{ 4 }), chunks[2].items);
    EXPECT_EQ(1.0f, chunks[0].z);
    EXPECT_EQ(2.0f, chunks[1].z);
}

TEST(Batching, keepsBlendedOrder)
{
    auto const blended = material(true);
    DrawList list;
    list.add(item(cubeMesh(), blended, 10.0f));
    list.add(item(cubeMesh(), blended, 9.0f));
    list.add(item(quadMesh(), blended, 8.0f));
    list.add(item(cubeMesh(), blended, 7.0f));
    list.add(item(cubeMesh(), blended, 6.0f));
    list.add(item(cubeMesh(), blended, 5.0f));

    auto const chunks = makeChunks(list, 2);

    ASSERT_EQ(4u, chunks.size());
    EXPECT_EQ((std::vector<size_t>{ 0, 1 }), chunks[0].items);
    EXPECT_EQ((std::vector<size_t>{ 2 }), chunks[1].items);
    EXPECT_EQ((std::vector<size_t>{ 3, 4 }), chunks[2].items);
    EXPECT_EQ((std::vector<size_t>{ 5 }), chunks[3].items);
    EXPECT_EQ(10.0f, chunks[0].z);
    EXPECT_EQ(8.0f, chunks[1].z);
    EXPECT_EQ(7.0f, chunks[2].z);
    EXPECT_EQ(5.0f, chunks[3].z);
}

TEST(Batching, blendedZDecreasesStrictlyOnTies)
{
    auto const blended = material(true);
    auto const other = material(true);
    DrawList list;
    list.add(item(cubeMesh(), blended, 4.0f));
    list.add(item(cubeMesh(), blended, 4.0f));
    list.add(item(cubeMesh(), other, 4.0f));
    list.add(item(cubeMesh(), blended, 4.0f));
    list.add(item(cubeMesh(), blended, 4.0f));

    auto const chunks = makeChunks(list, 2);

    ASSERT_EQ(3u, chunks.size());
    EXPECT_EQ((std::vector<size_t>{ 0, 1 }), chunks[0].items);
    EXPECT_EQ((std::vector<size_t>{ 2 }), chunks[1].items);
    EXPECT_EQ((std::vector<size_t>{ 3, 4 }), chunks[2].items);
    EXPECT_EQ(4.0f, chunks[0].z);
    EXPECT_LT(chunks[1].z, chunks[0].z);
    EXPECT_LT(chunks[2].z, chunks[1].z);
}

TEST(Batching, separatesOpaqueAndBlended)
{
    auto const opaque = material(false);
    auto const blended = material(true);
    DrawList list;
    list.add(item(cubeMesh(), opaque, 1.0f));
    list.add(item(cubeMesh(), blended, 4.0f));
    list.add(item(cubeMesh(), opaque, 2.0f));
    list.add(item(cubeMesh(), blended, 3.0f));
    list.sort();

    auto const chunks = makeChunks(list, 96);

    ASSERT_EQ(2u, chunks.size());
    EXPECT_EQ((std::vector<size_t>{ 0, 1 }), chunks[0].items);
    EXPECT_EQ((std::vector<size_t>{ 2, 3 }), chunks[1].items);
    EXPECT_EQ(1.0f, chunks[0].z);
    EXPECT_EQ(4.0f, chunks[1].z);
}

TEST(Batching, emptyList)
{
    EXPECT_TRUE(makeChunks(DrawList(), 96).empty());
}
