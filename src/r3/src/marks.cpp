#include "r3/marks.h"

#include "r3/material.h"
#include "r3/mesh.h"

#include <Eigen/Geometry>

#include <utility>

namespace r3
{

namespace
{
    class MarkProvider : public Provider
    {
    public:
        explicit MarkProvider(Source<std::vector<Mark>> marks) :
            marks_(std::move(marks))
        {
        }

        void emit(DrawList& list, View const& view, Time time) const override
        {
            auto const line = boneMesh();
            auto const point = markerMesh();
            auto const material = unlitMaterial();

            for (Mark const& mark : marks_.read(time))
            {
                bool const isLine = mark.kind == Mark::Kind::Line;
                ase::Vector3f const middle = isLine
                    ? ase::Vector3f(0.5f * (mark.a + mark.b))
                    : mark.a;

                DrawItem item;
                item.mesh = isLine ? line : point;
                item.material = material;
                item.object = markObject(mark);
                item.sortKey = (middle - view.eye).norm();
                list.add(std::move(item));
            }
        }

    private:
        Source<std::vector<Mark>> marks_;
    };
} // anonymous namespace

ObjectData markObject(Mark const& mark)
{
    ObjectData object;
    object.color << mark.color, 1.0f;

    if (mark.kind == Mark::Kind::Point)
    {
        Eigen::Affine3f const model = Eigen::Translation3f(mark.a)
            * Eigen::Scaling(mark.width);
        object.model = model.matrix();
        return object;
    }

    ase::Vector3f const along = mark.b - mark.a;
    float const length = along.norm();
    Eigen::Quaternionf const rotation = length > 0.0f
        ? Eigen::Quaternionf::FromTwoVectors(ase::Vector3f::UnitX(), along)
        : Eigen::Quaternionf::Identity();
    Eigen::Affine3f const model = Eigen::Translation3f(mark.a)
        * rotation
        * Eigen::Scaling(length, mark.width, mark.width);
    object.model = model.matrix();
    return object;
}

std::shared_ptr<Provider const> marks(Source<std::vector<Mark>> marks)
{
    return std::make_shared<MarkProvider>(std::move(marks));
}

} // namespace r3
