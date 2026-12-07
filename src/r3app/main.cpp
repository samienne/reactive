// A bqui app showing an r3 scene in a render view: a grid ground, boxes, a
// wall and a staircase. Drag to orbit the camera.
//
// The scene is an r3::Content shown through r3ui::View, the usual way to put
// r3 in a window. The camera is a MutableSource: an orbit is a value change,
// so a drag sets it and asks for a frame without touching the signal graph.

#include <bqui/widget/button.h>
#include <bqui/widget/hbox.h>
#include <bqui/widget/label.h>
#include <bqui/widget/vbox.h>
#include <bqui/modifier/onpointerdown.h>
#include <bqui/modifier/onpointermove.h>

#include <bqui/window.h>
#include <bqui/app.h>

#include <bq/signal/constant.h>

#include <r3ui/view.h>

#include <r3/boxes.h>
#include <r3/content.h>
#include <r3/ground.h>
#include <r3/pass.h>
#include <r3/source.h>
#include <r3/view.h>

#include <Eigen/Geometry>

#include <algorithm>
#include <cmath>
#include <exception>
#include <iostream>
#include <string>
#include <vector>

using namespace bqui;

namespace
{
    struct Orbit
    {
        float yaw = 0.6f;
        float pitch = 0.45f;
        float distance = 16.0f;
        ase::Vector3f target = ase::Vector3f(0.0f, 1.0f, 0.0f);

        r3::Camera camera() const
        {
            r3::Camera camera;
            camera.target = target;
            camera.position = target + distance * ase::Vector3f(
                    std::cos(pitch) * std::sin(yaw),
                    std::sin(pitch),
                    std::cos(pitch) * std::cos(yaw));
            return camera;
        }
    };

    r3::Box box(
            ase::Vector3f center,
            ase::Vector3f size,
            ase::Vector3f color,
            float yaw = 0.0f)
    {
        r3::Box b;
        b.center = center;
        b.size = size;
        b.color = color;
        b.rotation = Eigen::AngleAxisf(yaw, ase::Vector3f::UnitY());
        return b;
    }

    std::vector<r3::Box> scene()
    {
        std::vector<r3::Box> boxes;

        ase::Vector3f const brick(0.75f, 0.32f, 0.22f);
        ase::Vector3f const mortar(0.62f, 0.27f, 0.2f);
        for (int row = 0; row < 6; ++row)
        {
            float const shift = (row % 2) * 0.5f;
            for (int column = 0; column < 8; ++column)
            {
                boxes.push_back(box(
                            ase::Vector3f(
                                -4.0f + shift + column * 1.0f,
                                0.25f + row * 0.5f,
                                -5.0f),
                            ase::Vector3f(0.96f, 0.46f, 0.5f),
                            (row + column) % 2 ? brick : mortar));
            }
        }

        for (int step = 0; step < 8; ++step)
        {
            float const height = 0.3f * (step + 1);
            boxes.push_back(box(
                        ase::Vector3f(6.0f, height / 2.0f, -3.0f + step * 0.6f),
                        ase::Vector3f(2.0f, height, 0.6f),
                        ase::Vector3f(0.55f, 0.55f, 0.6f)));
        }

        boxes.push_back(box(
                    ase::Vector3f(-2.0f, 0.5f, 2.0f),
                    ase::Vector3f(1.0f, 1.0f, 1.0f),
                    ase::Vector3f(0.2f, 0.45f, 0.85f),
                    0.4f));
        boxes.push_back(box(
                    ase::Vector3f(0.5f, 0.75f, 1.0f),
                    ase::Vector3f(1.5f, 1.5f, 1.5f),
                    ase::Vector3f(0.9f, 0.7f, 0.2f),
                    -0.3f));
        boxes.push_back(box(
                    ase::Vector3f(2.5f, 0.4f, 3.5f),
                    ase::Vector3f(0.8f, 0.8f, 2.4f),
                    ase::Vector3f(0.25f, 0.7f, 0.35f),
                    1.1f));
        boxes.push_back(box(
                    ase::Vector3f(0.5f, 1.85f, 1.0f),
                    ase::Vector3f(0.7f, 0.7f, 0.7f),
                    ase::Vector3f(0.85f, 0.85f, 0.85f),
                    0.8f));

        return boxes;
    }
} // anonymous namespace

int main()
{
    Orbit orbit;
    r3::MutableSource<r3::Camera> camera(orbit.camera());

    r3::Content const content = r3::group({
            r3::content(r3::ground(r3::constant(r3::Ground()))),
            r3::content(r3::boxes(r3::constant(scene()))),
            });

    r3ui::View view(r3::forward(
                bq::signal::constant(camera.source()),
                content,
                bq::signal::constant(r3::constant(r3::Environment()))));

    auto update = [&orbit, &camera, &view]()
    {
        camera.set(orbit.camera());
        view.requestFrame();
    };

    auto zoom = [&orbit, update](float factor)
    {
        orbit.distance = std::clamp(orbit.distance * factor, 3.0f, 80.0f);
        update();
    };

    auto onDown = [](PointerButtonEvent const& e)
    {
        return e.button == 1 ? EventResult::possible : EventResult::reject;
    };

    auto onMove = [&orbit, update](ase::PointerMoveEvent const& e)
    {
        orbit.yaw -= e.rel.x() * 0.01f;
        orbit.pitch = std::clamp(
                orbit.pitch + e.rel.y() * 0.01f,
                0.05f,
                1.5f);
        update();
        return EventResult::accept;
    };

    auto ui = widget::vbox({
            widget::label(std::string("r3: drag to orbit")),
            widget::hbox({
                    view.widget()
                        | modifier::onPointerDown(onDown)
                        | modifier::onPointerMove(onMove),
                    widget::vbox({
                            widget::button("Zoom in",
                                    bq::signal::constant([zoom]()
                                        {
                                            zoom(0.8f);
                                        })),
                            widget::button("Zoom out",
                                    bq::signal::constant([zoom]()
                                        {
                                            zoom(1.25f);
                                        })),
                            }),
                    }),
            });

    try
    {
        App app;
        return app.addWindow(
                    window(bq::signal::constant<std::string>("r3")),
                    std::move(ui))
            .run();
    }
    catch (std::exception const& e)
    {
        std::cerr << "r3app: " << e.what() << "\n";
        return 1;
    }
}
