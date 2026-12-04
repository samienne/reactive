#include <r3/mesh.h>
#include <r3/skeleton.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

using namespace r3;

namespace
{
    ase::Vector3f apply(ObjectData const& object, ase::Vector3f const& p)
    {
        return (object.model * p.homogeneous()).head<3>();
    }

    BoneShape shape(float length)
    {
        BoneShape bone;
        bone.length = length;
        bone.startWidth = 0.2f;
        bone.endWidth = 0.1f;
        bone.depth = 0.3f;
        bone.color = ase::Vector4f(0.1f, 0.2f, 0.3f, 1.0f);
        return bone;
    }

    BonePose pose(ase::Vector3f origin, float angle)
    {
        BonePose bone;
        bone.origin = origin;
        bone.rotation = Eigen::AngleAxisf(angle, ase::Vector3f::UnitZ());
        return bone;
    }
} // anonymous namespace

TEST(R3Skeleton, boneObjectPlacesBoneFromJointAlongItsDirection)
{
    ase::Vector3f const origin(1, 2, 3);
    ObjectData const object = boneObject(
            shape(2.0f),
            pose(origin, 3.14159265f / 2.0f));

    EXPECT_TRUE(apply(object, ase::Vector3f::Zero()).isApprox(origin));
    EXPECT_TRUE(apply(object, ase::Vector3f(1, 0, 0)).isApprox(
                ase::Vector3f(1, 4, 3)));
    EXPECT_TRUE(apply(object, ase::Vector3f(0, 1, 0)).isApprox(
                ase::Vector3f(0.8f, 2, 3)));
    EXPECT_TRUE(apply(object, ase::Vector3f(0, 0, 1)).isApprox(
                ase::Vector3f(1, 2, 3.3f)));
}

TEST(R3Skeleton, boneObjectCarriesColorAndTaper)
{
    ObjectData const object = boneObject(shape(1.0f), BonePose());

    EXPECT_FLOAT_EQ(0.5f, object.params.x());
    EXPECT_TRUE(object.color.isApprox(ase::Vector4f(0.1f, 0.2f, 0.3f, 1)));

    BoneShape flat = shape(1.0f);
    flat.startWidth = 0.0f;
    EXPECT_FLOAT_EQ(1.0f, boneObject(flat, BonePose()).params.x());
}

TEST(R3Skeleton, boneMeshSpansUnitLength)
{
    auto const mesh = boneMesh();
    auto const& vertices = mesh->getVertices();

    ASSERT_EQ(24u * 6u, vertices.size());
    EXPECT_EQ(36u, mesh->getIndices().size());

    float minX = 1.0f;
    float maxX = 0.0f;
    for (size_t i = 0; i < vertices.size(); i += 6)
    {
        minX = std::min(minX, vertices[i]);
        maxX = std::max(maxX, vertices[i]);
        EXPECT_NEAR(0.5f, std::abs(vertices[i + 1]), 1e-6f);
        EXPECT_NEAR(0.5f, std::abs(vertices[i + 2]), 1e-6f);
    }
    EXPECT_FLOAT_EQ(0.0f, minX);
    EXPECT_FLOAT_EQ(1.0f, maxX);
}

TEST(R3Skeleton, providerEmitsSharedBonesSortedByMidpoint)
{
    SkeletonShape skeletonShape;
    skeletonShape.bones = { shape(2.0f), shape(1.0f), shape(1.0f) };

    Pose bones;
    bones.bones = {
        pose(ase::Vector3f(0, 0, 0), 0.0f),
        pose(ase::Vector3f(0, 5, 0), 0.0f),
    };

    auto const provider = skeleton(skeletonShape, constant(bones));

    View view;
    view.eye = ase::Vector3f(1, 0, 10);
    DrawList list;
    provider->emit(list, view, Time(0));

    auto const& items = list.getItems();
    ASSERT_EQ(2u, items.size());
    EXPECT_EQ(boneMesh(), items[0].mesh);
    EXPECT_FLOAT_EQ(10.0f, items[0].sortKey);
    EXPECT_NEAR(
            (ase::Vector3f(0.5f, 5, 0) - view.eye).norm(),
            items[1].sortKey,
            1e-5f);
}
