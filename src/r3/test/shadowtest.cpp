#include <r3/boxes.h>
#include <r3/material.h>
#include <r3/mesh.h>
#include <r3/shadow.h>

#include <gtest/gtest.h>

#include <limits>
#include <memory>
#include <utility>
#include <vector>

using namespace r3;

namespace
{
    ase::Vector3f apply(ase::Matrix4f const& m, ase::Vector3f const& p)
    {
        return (m * p.homogeneous()).head<3>();
    }

    class ItemProvider : public Provider
    {
    public:
        explicit ItemProvider(DrawItem item) :
            item_(std::move(item))
        {
        }

        void emit(DrawList& list, View const&, Time) const override
        {
            list.add(item_);
        }

        void set(DrawItem item)
        {
            item_ = std::move(item);
        }

    private:
        DrawItem item_;
    };
} // anonymous namespace

TEST(R3Shadow, matrixMovesPointsAlongTheLightOntoThePlane)
{
    ase::Vector3f const light(0.4f, 0.8f, -0.2f);
    float const height = 0.5f;
    ase::Matrix4f const m = flatShadowMatrix(light, height);

    ase::Vector3f const onPlane(3, height, -1);
    EXPECT_TRUE(apply(m, onPlane).isApprox(onPlane));

    ase::Vector3f const p(1, 2.5f, 1);
    ase::Vector3f const shadow = apply(m, p);
    EXPECT_FLOAT_EQ(shadow.y(), height);
    ase::Vector3f const towardsLight = p - shadow;
    EXPECT_NEAR(towardsLight.cross(light).norm(), 0.0f, 1e-5f);
    EXPECT_GT(towardsLight.dot(light), 0.0f);
}

TEST(R3Shadow, flattensOpaqueItemsWithTheirVertexBody)
{
    Box box;
    box.center = ase::Vector3f(0, 2, 0);
    FlatShadow shadow;
    shadow.lightDirection = ase::Vector3f(0, 1, 0);
    shadow.height = 0.01f;
    auto const provider = flatShadow(
            { boxes(constant(std::vector<Box>{ box })) },
            constant(shadow));

    DrawList list;
    provider->emit(list, View(), Time(0));
    ASSERT_EQ(list.getItems().size(), 1u);
    DrawItem const& item = list.getItems()[0];
    EXPECT_EQ(item.mesh, cubeMesh());
    EXPECT_TRUE(item.material->isBlended());
    EXPECT_EQ(item.material->getCullMode(), ase::CullMode::Back);
    EXPECT_EQ(
            item.material->getVertexSource(),
            litMaterial()->getVertexSource());
    EXPECT_EQ(item.object.color, shadow.color);
    EXPECT_TRUE(apply(item.object.model, ase::Vector3f(0.5f, 0.5f, 0.5f))
            .isApprox(ase::Vector3f(0.5f, 0.01f, 0.5f)));

    DrawList again;
    provider->emit(again, View(), Time(0));
    EXPECT_EQ(again.getItems()[0].material, item.material);
}

TEST(R3Shadow, blendedItemsAndLowLightCastNothing)
{
    DrawItem ghost;
    ghost.mesh = boneMesh();
    ghost.material = ghostMaterial();
    ProviderList const casters = {
        std::make_shared<ItemProvider>(ghost),
    };

    DrawList list;
    flatShadow(casters, constant(FlatShadow()))->emit(list, View(), Time(0));
    EXPECT_TRUE(list.getItems().empty());

    Box box;
    FlatShadow low;
    low.lightDirection = ase::Vector3f(1, 0, 0);
    flatShadow({ boxes(constant(std::vector<Box>{ box })) }, constant(low))
        ->emit(list, View(), Time(0));
    EXPECT_TRUE(list.getItems().empty());
}

TEST(R3Shadow, slantedLightShiftsTheShadowAwayFromIt)
{
    Box box;
    box.center = ase::Vector3f(0, 2, 0);
    FlatShadow shadow;
    shadow.lightDirection = ase::Vector3f(1, 1, -0.5f);
    shadow.height = 0.0f;
    DrawList list;
    flatShadow({ boxes(constant(std::vector<Box>{ box })) }, constant(shadow))
        ->emit(list, View(), Time(0));
    ASSERT_EQ(list.getItems().size(), 1u);
    ase::Vector3f const center =
        apply(list.getItems()[0].object.model, ase::Vector3f::Zero());
    EXPECT_TRUE(center.isApprox(ase::Vector3f(-2, 0, 1)));
}

TEST(R3Shadow, nanLightCastsNothing)
{
    Box box;
    FlatShadow nan;
    nan.lightDirection = ase::Vector3f(
            0,
            std::numeric_limits<float>::quiet_NaN(),
            0);
    DrawList list;
    flatShadow({ boxes(constant(std::vector<Box>{ box })) }, constant(nan))
        ->emit(list, View(), Time(0));
    EXPECT_TRUE(list.getItems().empty());
}

TEST(R3Shadow, dropsTheMaterialsOfCastersNobodyHolds)
{
    DrawItem item;
    item.mesh = cubeMesh();
    item.material = std::make_shared<Material const>(
            litMaterial()->getVertexSource(),
            "out vec4 result;\nvoid main() { result = vec4(1.0); }\n",
            ase::CullMode::Back);
    std::weak_ptr<Material const> const caster = item.material;
    auto casters = std::make_shared<ItemProvider>(item);
    item.material.reset();
    auto const provider = flatShadow({ casters }, constant(FlatShadow()));

    std::weak_ptr<Material const> shadow;
    {
        DrawList list;
        provider->emit(list, View(), Time(0));
        ASSERT_EQ(list.getItems().size(), 1u);
        shadow = list.getItems()[0].material;
    }
    EXPECT_FALSE(shadow.expired());

    item.material = litMaterial();
    casters->set(item);
    EXPECT_FALSE(caster.expired());
    DrawList list;
    provider->emit(list, View(), Time(0));
    EXPECT_TRUE(caster.expired());
    EXPECT_TRUE(shadow.expired());
}
