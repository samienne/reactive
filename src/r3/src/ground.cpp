#include "r3/ground.h"

#include "r3/material.h"
#include "r3/mesh.h"

#include <Eigen/Geometry>

#include <cmath>
#include <utility>

namespace r3
{

namespace
{
    class GroundProvider : public Provider
    {
    public:
        explicit GroundProvider(Source<Ground> ground) :
            ground_(std::move(ground))
        {
        }

        void emit(DrawList& list, View const& view, Time time) const override
        {
            Ground const ground = ground_.read(time);
            float const side = 2.0f * ground.extent;

            DrawItem item;
            item.mesh = quadMesh();
            item.material = gridMaterial();
            item.object.model = Eigen::Affine3f(
                    Eigen::Scaling(side, 1.0f, side)).matrix();
            item.object.color << ground.color, 1.0f;
            item.object.params << ground.lineColor, ground.cellSize;
            item.sortKey = std::abs(view.eye.y());
            list.add(std::move(item));
        }

    private:
        Source<Ground> ground_;
    };
} // anonymous namespace

std::shared_ptr<Provider const> ground(Source<Ground> ground)
{
    return std::make_shared<GroundProvider>(std::move(ground));
}

} // namespace r3
