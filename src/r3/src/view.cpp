#include "r3/view.h"

#include <cmath>

namespace r3
{

ase::Matrix4f perspective(float fovY, float aspect, float zNear, float zFar)
{
    if (!(aspect > 0.0f) || !std::isfinite(aspect))
    {
        aspect = 1.0f;
    }

    float const f = 1.0f / std::tan(fovY / 2.0f);
    ase::Matrix4f m = ase::Matrix4f::Zero();
    m(0, 0) = f / aspect;
    m(1, 1) = f;
    m(2, 2) = (zFar + zNear) / (zNear - zFar);
    m(2, 3) = 2.0f * zFar * zNear / (zNear - zFar);
    m(3, 2) = -1.0f;
    return m;
}

ase::Matrix4f lookAt(
        ase::Vector3f const& eye,
        ase::Vector3f const& target,
        ase::Vector3f const& up)
{
    ase::Vector3f const f = (target - eye).normalized();
    ase::Vector3f const s = f.cross(up).normalized();
    ase::Vector3f const u = s.cross(f);

    ase::Matrix4f m = ase::Matrix4f::Identity();
    m.block<1, 3>(0, 0) = s.transpose();
    m.block<1, 3>(1, 0) = u.transpose();
    m.block<1, 3>(2, 0) = -f.transpose();
    m(0, 3) = -s.dot(eye);
    m(1, 3) = -u.dot(eye);
    m(2, 3) = f.dot(eye);
    return m;
}

View makeView(Camera const& camera, ase::Vector2i size)
{
    float const aspect = size.x() > 0 && size.y() > 0
        ? static_cast<float>(size.x()) / static_cast<float>(size.y())
        : 1.0f;

    View view;
    view.view = lookAt(camera.position, camera.target, camera.up);
    view.projection = perspective(
            camera.fovY,
            aspect,
            camera.zNear,
            camera.zFar);
    view.eye = camera.position;
    view.size = size;
    return view;
}

std::optional<ase::Vector2f> projectToPixel(
        View const& view,
        ase::Vector3f const& point)
{
    ase::Vector4f const clip = view.projection * view.view
        * point.homogeneous();
    if (!(clip.w() > 0.0f))
    {
        return std::nullopt;
    }

    float const x = clip.x() / clip.w();
    float const y = clip.y() / clip.w();
    return ase::Vector2f(
            (x + 1.0f) / 2.0f * static_cast<float>(view.size.x()),
            (1.0f - y) / 2.0f * static_cast<float>(view.size.y()));
}

} // namespace r3
