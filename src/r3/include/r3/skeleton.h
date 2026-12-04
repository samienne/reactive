#pragma once

#include "drawlist.h"
#include "provider.h"
#include "source.h"

#include "r3visibility.h"

#include <ase/vector.h>

#include <Eigen/Geometry>

#include <memory>
#include <vector>

namespace r3
{
    /**
     * @brief The fixed shape of one bone: a box tapering along the bone.
     *
     * The bone runs @c length along its local +x from its proximal joint.
     * Its local y extent goes from @c startWidth at the joint to
     * @c endWidth at the far end; its local z extent starts at @c depth
     * and tapers by the same ratio. @c color is linear.
     */
    struct BoneShape
    {
        float length = 1.0f;
        float startWidth = 0.1f;
        float endWidth = 0.1f;
        float depth = 0.1f;
        ase::Vector4f color = ase::Vector4f(0.8f, 0.8f, 0.8f, 1.0f);
    };

    /**
     * @brief The bone shapes of a skeleton, indexed like Pose::bones.
     */
    struct SkeletonShape
    {
        std::vector<BoneShape> bones;
    };

    /**
     * @brief Where one bone is in the world.
     *
     * @c origin is the proximal joint; @c rotation turns the bone's local
     * axes, so the bone points along `rotation * +x`.
     */
    struct BonePose
    {
        ase::Vector3f origin = ase::Vector3f::Zero();
        Eigen::Quaternionf rotation = Eigen::Quaternionf::Identity();
    };

    /**
     * @brief Every bone of a skeleton at one moment, indexed like
     * SkeletonShape::bones.
     */
    struct Pose
    {
        std::vector<BonePose> bones;
    };

    /**
     * @brief The values boneMaterial() draws @p shape at @p pose with.
     *
     * The model maps boneMesh() onto the bone; `params.x` is the taper
     * ratio `endWidth / startWidth`, 1 when @c startWidth is not positive.
     */
    R3_EXPORT ObjectData boneObject(
            BoneShape const& shape,
            BonePose const& pose);

    /**
     * @brief Draws the bones of @p shape at the pose @p pose reads.
     *
     * Bones are drawn with boneMesh() and boneMaterial(). Only bones that
     * both have are drawn; the rest of the longer one is ignored.
     */
    R3_EXPORT std::shared_ptr<Provider const> skeleton(
            SkeletonShape shape,
            Source<Pose> pose);
} // namespace r3
