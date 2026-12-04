#include <r3/marks.h>
#include <r3/material.h>
#include <r3/mesh.h>

#include <gtest/gtest.h>

#include <cmath>

using namespace r3;

namespace
{
    ase::Vector3f apply(ObjectData const& object, ase::Vector3f const& p)
    {
        return (object.model * p.homogeneous()).head<3>();
    }

    void expectNear(ase::Vector3f const& a, ase::Vector3f const& b)
    {
        EXPECT_NEAR(a.x(), b.x(), 1e-5f);
        EXPECT_NEAR(a.y(), b.y(), 1e-5f);
        EXPECT_NEAR(a.z(), b.z(), 1e-5f);
    }

    Mark line(ase::Vector3f a, ase::Vector3f b, float width)
    {
        Mark mark;
        mark.kind = Mark::Kind::Line;
        mark.a = a;
        mark.b = b;
        mark.width = width;
        return mark;
    }
} // anonymous namespace

TEST(R3Marks, pointIsCentredAndScaledByWidth)
{
    Mark mark;
    mark.a = ase::Vector3f(1, 2, 3);
    mark.width = 0.2f;
    mark.color = ase::Vector3f(0.1f, 0.2f, 0.3f);

    ObjectData const object = markObject(mark);
    expectNear(apply(object, ase::Vector3f::Zero()), mark.a);
    expectNear(
            apply(object, ase::Vector3f(0.5f, 0, 0)),
            ase::Vector3f(1.1f, 2, 3));
    EXPECT_EQ(object.color, ase::Vector4f(0.1f, 0.2f, 0.3f, 1.0f));
}

TEST(R3Marks, lineRunsFromAToBWithWidth)
{
    ase::Vector3f const a(1, 0, 0);
    ase::Vector3f const b(1, 0, -2);
    ObjectData const object = markObject(line(a, b, 0.1f));

    expectNear(apply(object, ase::Vector3f::Zero()), a);
    expectNear(apply(object, ase::Vector3f(1, 0, 0)), b);
    ase::Vector3f const side = apply(object, ase::Vector3f(0, 0.5f, 0)) - a;
    EXPECT_NEAR(side.norm(), 0.05f, 1e-5f);
    EXPECT_NEAR(side.dot(b - a), 0.0f, 1e-5f);
}

TEST(R3Marks, lineAgainstXAndEmptyLineStayFinite)
{
    ase::Vector3f const a(0, 1, 0);
    ObjectData const back = markObject(line(a, a - ase::Vector3f::UnitX(), 1));
    expectNear(apply(back, ase::Vector3f(1, 0, 0)), a - ase::Vector3f::UnitX());

    ObjectData const empty = markObject(line(a, a, 1));
    EXPECT_TRUE(empty.model.allFinite());
    expectNear(apply(empty, ase::Vector3f(1, 0, 0)), a);
}

TEST(R3Marks, providerEmitsOneUnlitItemPerMark)
{
    Mark point;
    point.a = ase::Vector3f(0, 0, -3);
    std::vector<Mark> const marks = {
        point,
        line(ase::Vector3f(0, 0, -1), ase::Vector3f(0, 0, -5), 0.1f),
    };

    DrawList list;
    View view;
    r3::marks(constant(marks))->emit(list, view, Time(0));

    auto const& items = list.getItems();
    ASSERT_EQ(items.size(), 2u);
    EXPECT_EQ(items[0].mesh, markerMesh());
    EXPECT_EQ(items[1].mesh, boneMesh());
    for (auto const& item : items)
    {
        EXPECT_EQ(item.material, unlitMaterial());
        EXPECT_NEAR(item.sortKey, 3.0f, 1e-5f);
    }
}

TEST(R3Marks, markerMeshWindsEveryFaceOutward)
{
    auto const& v = markerMesh()->getVertices();
    ASSERT_EQ(v.size(), 8u * 3u * 6u);
    for (size_t face = 0; face < 8; ++face)
    {
        float const* f = v.data() + face * 18;
        ase::Vector3f const p0(f[0], f[1], f[2]);
        ase::Vector3f const p1(f[6], f[7], f[8]);
        ase::Vector3f const p2(f[12], f[13], f[14]);
        ase::Vector3f const normal(f[3], f[4], f[5]);
        EXPECT_GT((p1 - p0).cross(p2 - p0).dot(normal), 0.0f);
        EXPECT_GT(p0.dot(normal), 0.0f);
        EXPECT_NEAR(normal.norm(), 1.0f, 1e-5f);
    }
}
