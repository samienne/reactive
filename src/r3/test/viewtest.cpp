#include <r3/view.h>

#include <gtest/gtest.h>

#include <cmath>

using namespace r3;

namespace
{
    ase::Vector3f project(ase::Matrix4f const& m, ase::Vector3f const& p)
    {
        ase::Vector4f const clip = m * p.homogeneous();
        return clip.head<3>() / clip.w();
    }
} // anonymous namespace

TEST(R3View, perspectiveMapsNearAndFarToClipRange)
{
    ase::Matrix4f const m = perspective(1.0f, 2.0f, 0.5f, 100.0f);

    EXPECT_NEAR(-1.0f, project(m, ase::Vector3f(0, 0, -0.5f)).z(), 1e-5f);
    EXPECT_NEAR(1.0f, project(m, ase::Vector3f(0, 0, -100.0f)).z(), 1e-4f);
}

TEST(R3View, perspectiveMapsFieldOfViewToEdges)
{
    float const fovY = 1.0f;
    float const aspect = 2.0f;
    ase::Matrix4f const m = perspective(fovY, aspect, 0.5f, 100.0f);

    float const y = std::tan(fovY / 2.0f) * 10.0f;
    ase::Vector3f const top = project(m, ase::Vector3f(0, y, -10.0f));
    ase::Vector3f const right = project(
            m,
            ase::Vector3f(y * aspect, 0, -10.0f));

    EXPECT_NEAR(1.0f, top.y(), 1e-5f);
    EXPECT_NEAR(1.0f, right.x(), 1e-5f);
}

TEST(R3View, lookAtPutsEyeAtOriginAndTargetAhead)
{
    ase::Vector3f const eye(3.0f, 4.0f, 5.0f);
    ase::Vector3f const target(1.0f, 0.0f, -2.0f);
    ase::Matrix4f const m = lookAt(eye, target, ase::Vector3f::UnitY());

    ase::Vector3f const e = project(m, eye);
    ase::Vector3f const t = project(m, target);

    EXPECT_NEAR(0.0f, e.norm(), 1e-5f);
    EXPECT_NEAR(0.0f, t.x(), 1e-5f);
    EXPECT_NEAR(0.0f, t.y(), 1e-5f);
    EXPECT_NEAR(-(target - eye).norm(), t.z(), 1e-5f);
}

TEST(R3View, lookAtKeepsUpOnScreen)
{
    ase::Matrix4f const m = lookAt(
            ase::Vector3f(0.0f, 0.0f, 5.0f),
            ase::Vector3f::Zero(),
            ase::Vector3f::UnitY());

    ase::Vector3f const up = project(m, ase::Vector3f(0.0f, 1.0f, 0.0f));
    ase::Vector3f const right = project(m, ase::Vector3f(1.0f, 0.0f, 0.0f));

    EXPECT_NEAR(1.0f, up.y(), 1e-5f);
    EXPECT_NEAR(1.0f, right.x(), 1e-5f);
}

TEST(R3View, makeViewFollowsCamera)
{
    Camera camera;
    camera.position = ase::Vector3f(1.0f, 2.0f, 3.0f);

    View const view = makeView(camera, ase::Vector2i(800, 400));

    EXPECT_EQ(camera.position, view.eye);
    EXPECT_EQ(ase::Vector2i(800, 400), view.size);
    EXPECT_TRUE(view.view.isApprox(
                lookAt(camera.position, camera.target, camera.up)));
    EXPECT_TRUE(view.projection.isApprox(
                perspective(camera.fovY, 2.0f, camera.zNear, camera.zFar)));
}

TEST(R3View, perspectiveTakesZeroAspectAsSquare)
{
    ase::Matrix4f const m = perspective(1.0f, 0.0f, 0.5f, 100.0f);

    EXPECT_TRUE(m.allFinite());
    EXPECT_TRUE(m.isApprox(perspective(1.0f, 1.0f, 0.5f, 100.0f)));
}

TEST(R3View, makeViewOfEmptySizeIsFinite)
{
    Camera const camera;
    ase::Matrix4f const square = perspective(
            camera.fovY,
            1.0f,
            camera.zNear,
            camera.zFar);

    for (ase::Vector2i const size : {
                ase::Vector2i(0, 400),
                ase::Vector2i(800, 0),
                ase::Vector2i(0, 0) })
    {
        View const view = makeView(camera, size);

        EXPECT_TRUE(view.projection.allFinite());
        EXPECT_TRUE(view.projection.isApprox(square));
    }
}

TEST(R3View, projectToPixelPutsTargetAtCentre)
{
    Camera const camera;
    View const view = makeView(camera, ase::Vector2i(640, 360));

    auto const pixel = projectToPixel(view, camera.target);

    ASSERT_TRUE(pixel.has_value());
    EXPECT_NEAR(320.0f, pixel->x(), 1e-3f);
    EXPECT_NEAR(180.0f, pixel->y(), 1e-3f);
}

TEST(R3View, projectToPixelPutsUpAndRightOnScreen)
{
    Camera const camera;
    View const view = makeView(camera, ase::Vector2i(640, 360));

    auto const centre = projectToPixel(view, camera.target);
    auto const above = projectToPixel(
            view,
            camera.target + ase::Vector3f(0.0f, 1.0f, 0.0f));
    auto const right = projectToPixel(
            view,
            camera.target + ase::Vector3f(1.0f, 0.0f, 0.0f));

    ASSERT_TRUE(centre && above && right);
    EXPECT_LT(above->y(), centre->y());
    EXPECT_GT(right->x(), centre->x());
}

TEST(R3View, projectToPixelIsEmptyBehindTheEye)
{
    Camera const camera;
    View const view = makeView(camera, ase::Vector2i(640, 360));

    ase::Vector3f const behind = camera.position
        + (camera.position - camera.target);

    EXPECT_FALSE(projectToPixel(view, behind).has_value());
}
