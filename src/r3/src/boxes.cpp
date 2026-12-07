#include "r3/boxes.h"

#include "r3/material.h"
#include "r3/mesh.h"

#include <utility>

namespace r3
{

namespace
{
    class BoxProvider : public Provider
    {
    public:
        explicit BoxProvider(Source<std::vector<Box>> boxes) :
            boxes_(std::move(boxes))
        {
        }

        void emit(DrawList& list, View const& view, Time time) const override
        {
            auto const mesh = cubeMesh();
            auto const material = litMaterial();

            for (auto const& box : boxes_.read(time))
            {
                Eigen::Affine3f const model = Eigen::Translation3f(box.center)
                    * box.rotation
                    * Eigen::Scaling(box.size);

                DrawItem item;
                item.mesh = mesh;
                item.material = material;
                item.object.model = model.matrix();
                item.object.color << box.color, 1.0f;
                item.sortKey = (box.center - view.eye).norm();
                list.add(std::move(item));
            }
        }

    private:
        Source<std::vector<Box>> boxes_;
    };
} // anonymous namespace

std::shared_ptr<Provider const> boxes(Source<std::vector<Box>> boxes)
{
    return std::make_shared<BoxProvider>(std::move(boxes));
}

} // namespace r3
