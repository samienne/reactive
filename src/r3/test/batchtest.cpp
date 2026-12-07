#include <r3/batch.h>
#include <r3/material.h>
#include <r3/mesh.h>
#include <r3/view.h>

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

using namespace r3;

namespace
{
    struct Row
    {
        int index = 0;
        float x = 0.0f;
    };

    using Table = std::shared_ptr<std::vector<Row> const>;

    Table table()
    {
        return std::make_shared<std::vector<Row> const>(std::vector<Row>{
                { 0, 1.0f },
                { 1, 2.0f },
                { 2, 3.0f },
                { 3, 4.0f },
                });
    }

    View view()
    {
        Camera camera;
        camera.position = ase::Vector3f::Zero();
        camera.target = ase::Vector3f(1.0f, 0.0f, 0.0f);
        return makeView(camera, ase::Vector2i(64, 64));
    }
} // anonymous namespace

TEST(Batch, callsTheRulePerRowAtTheClockTime)
{
    auto calls = std::make_shared<std::vector<std::pair<int, Time>>>();
    auto const provider = batch(
            constant(table()),
            [calls](Row const& row, Time t) -> std::optional<ObjectData>
            {
                calls->emplace_back(row.index, t);
                if (row.index % 2 == 1)
                {
                    return std::nullopt;
                }

                ObjectData object;
                object.model(0, 3) = row.x;
                object.params.x() = static_cast<float>(row.index);
                return object;
            },
            cubeMesh(),
            litMaterial(),
            map([](Time time) { return time * 2; }));

    DrawList list;
    provider->emit(list, view(), Time(1000));

    std::vector<std::pair<int, Time>> const expected = {
        { 0, Time(2000) },
        { 1, Time(2000) },
        { 2, Time(2000) },
        { 3, Time(2000) },
    };
    EXPECT_EQ(expected, *calls);

    auto const& items = list.getItems();
    ASSERT_EQ(2u, items.size());
    EXPECT_EQ(0.0f, items[0].object.params.x());
    EXPECT_EQ(2.0f, items[1].object.params.x());
    EXPECT_FLOAT_EQ(1.0f, items[0].sortKey);
    EXPECT_FLOAT_EQ(3.0f, items[1].sortKey);
    EXPECT_EQ(cubeMesh(), items[0].mesh);
    EXPECT_EQ(litMaterial(), items[1].material);
}

TEST(Batch, defaultClockIsTheFrameTime)
{
    std::optional<Time> seen;
    auto const provider = batch(
            constant(table()),
            [&seen](Row const&, Time t) -> std::optional<ObjectData>
            {
                seen = t;
                return std::nullopt;
            },
            cubeMesh(),
            litMaterial());

    DrawList list;
    provider->emit(list, view(), Time(1234));

    EXPECT_EQ(Time(1234), seen);
    EXPECT_TRUE(list.getItems().empty());
}

TEST(Batch, emptyTableEmitsNothing)
{
    auto const provider = batch(
            constant(Table()),
            [](Row const&, Time) -> std::optional<ObjectData>
            {
                return ObjectData();
            },
            cubeMesh(),
            litMaterial());

    DrawList list;
    provider->emit(list, view(), Time(0));

    EXPECT_TRUE(list.getItems().empty());
}
