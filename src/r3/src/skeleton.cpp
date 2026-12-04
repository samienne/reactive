#include "r3/skeleton.h"

#include "r3/material.h"
#include "r3/mesh.h"

#include <algorithm>
#include <utility>

namespace r3
{

namespace
{
    class SkeletonProvider : public Provider
    {
    public:
        SkeletonProvider(SkeletonShape shape, Source<Pose> pose) :
            shape_(std::move(shape)),
            pose_(std::move(pose))
        {
        }

        void emit(DrawList& list, View const& view, Time time) const override
        {
            auto const mesh = boneMesh();
            auto const material = boneMaterial();
            Pose const pose = pose_.read(time);
            size_t const count = std::min(
                    shape_.bones.size(),
                    pose.bones.size());

            for (size_t i = 0; i < count; ++i)
            {
                DrawItem item;
                item.mesh = mesh;
                item.material = material;
                item.object = boneObject(shape_.bones[i], pose.bones[i]);
                ase::Vector3f const middle = (item.object.model
                        * ase::Vector4f(0.5f, 0.0f, 0.0f, 1.0f)).head<3>();
                item.sortKey = (middle - view.eye).norm();
                list.add(std::move(item));
            }
        }

    private:
        SkeletonShape shape_;
        Source<Pose> pose_;
    };
} // anonymous namespace

ObjectData boneObject(BoneShape const& shape, BonePose const& pose)
{
    Eigen::Affine3f const model = Eigen::Translation3f(pose.origin)
        * pose.rotation
        * Eigen::Scaling(shape.length, shape.startWidth, shape.depth);

    ObjectData object;
    object.model = model.matrix();
    object.color = shape.color;
    object.params.x() = shape.startWidth > 0.0f
        ? shape.endWidth / shape.startWidth
        : 1.0f;
    return object;
}

std::shared_ptr<Provider const> skeleton(
        SkeletonShape shape,
        Source<Pose> pose)
{
    return std::make_shared<SkeletonProvider>(
            std::move(shape),
            std::move(pose));
}

} // namespace r3
