#include "r3/shadow.h"

#include "ownedcache.h"

#include "r3/material.h"

#include <cassert>
#include <mutex>
#include <utility>

namespace r3
{

namespace
{
    char const* const shadowFragmentSource =
        "out vec4 result;\n"
        "void main()\n"
        "{\n"
        "    result = vec4(item.color.rgb * item.color.a, item.color.a);\n"
        "}\n";

    float const minimumLightHeight = 1e-3f;

    class ShadowProvider : public Provider
    {
    public:
        ShadowProvider(ProviderList casters, Source<FlatShadow> shadow) :
            casters_(std::move(casters)),
            shadow_(std::move(shadow))
        {
        }

        void emit(DrawList& list, View const& view, Time time) const override
        {
            FlatShadow const shadow = shadow_.read(time);
            float const lightHeight = shadow.lightDirection.normalized().y();
            if (!(lightHeight >= minimumLightHeight))
            {
                return;
            }

            ase::Matrix4f const flatten = flatShadowMatrix(
                    shadow.lightDirection,
                    shadow.height);
            DrawList const cast = collect(casters_, view, time);
            for (DrawItem const& caster : cast.getItems())
            {
                if (caster.material->isBlended())
                {
                    continue;
                }

                DrawItem item;
                item.mesh = caster.mesh;
                item.material = shadowMaterial(caster.material);
                item.object = caster.object;
                item.object.model = flatten * caster.object.model;
                item.object.color = shadow.color;
                ase::Vector3f const at =
                    item.object.model.block<3, 1>(0, 3);
                item.sortKey = (at - view.eye).norm();
                list.add(std::move(item));
            }

            std::lock_guard<std::mutex> lock(mutex_);
            materials_.evictUnshared();
        }

    private:
        std::shared_ptr<Material const> shadowMaterial(
                std::shared_ptr<Material const> const& caster) const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (auto* shadow = materials_.find(caster.get()))
            {
                return *shadow;
            }
            return materials_.insert(
                    caster,
                    std::make_shared<Material const>(
                        caster->getVertexSource(),
                        shadowFragmentSource,
                        ase::CullMode::Back,
                        true));
        }

        ProviderList casters_;
        Source<FlatShadow> shadow_;
        mutable std::mutex mutex_;
        mutable OwnedCache<Material, std::shared_ptr<Material const>>
            materials_;
    };
} // anonymous namespace

ase::Matrix4f flatShadowMatrix(
        ase::Vector3f const& lightDirection,
        float height)
{
    assert(lightDirection.y() > 0.0f);
    float const sx = lightDirection.x() / lightDirection.y();
    float const sz = lightDirection.z() / lightDirection.y();

    ase::Matrix4f m = ase::Matrix4f::Identity();
    m(0, 1) = -sx;
    m(0, 3) = sx * height;
    m(1, 1) = 0.0f;
    m(1, 3) = height;
    m(2, 1) = -sz;
    m(2, 3) = sz * height;
    return m;
}

std::shared_ptr<Provider const> flatShadow(
        ProviderList casters,
        Source<FlatShadow> shadow)
{
    return std::make_shared<ShadowProvider>(
            std::move(casters),
            std::move(shadow));
}

} // namespace r3
