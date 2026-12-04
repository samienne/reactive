// Renders r3 scenes without a window and writes them as PPM images, with
// optional pixel checks that serve as a GPU regression test. With --check
// and no --out it writes no images; otherwise they go to --out, by default
// the current directory.

#include "crowd.h"

#include <r3/batch.h>
#include <r3/boxes.h>
#include <r3/ground.h>
#include <r3/marks.h>
#include <r3/material.h>
#include <r3/mesh.h>
#include <r3/pass.h>
#include <r3/playback.h>
#include <r3/shadow.h>
#include <r3/skeleton.h>
#include <r3/snapshot.h>
#include <r3/source.h>
#include <r3/track.h>
#include <r3/view.h>

#include <ase/platform.h>
#include <ase/readback.h>
#include <ase/rendercontext.h>

#include <btl/runloop.h>

#include <Eigen/Geometry>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    using namespace r3shot;

    struct Options
    {
        std::vector<std::string> scenes = { "boxes" };
        ase::Vector2i size = ase::Vector2i(640, 360);
        std::vector<float> times = { 0.0f };
        std::optional<std::string> out;
        bool check = false;
    };

    using Rgb = std::array<int, 3>;

    Rgb pixelAt(ase::ReadbackImage const& image, int x, int y)
    {
        size_t const i = (static_cast<size_t>(y) * image.size.x() + x) * 4;
        return {
            image.pixels[i],
            image.pixels[i + 1],
            image.pixels[i + 2],
        };
    }

    std::string format(Rgb const& c)
    {
        std::ostringstream s;
        s << "(" << c[0] << "," << c[1] << "," << c[2] << ")";
        return s.str();
    }

    Rgb srgb(ase::Vector3f const& linear)
    {
        return {
            r3::linearToSrgb8(linear.x()),
            r3::linearToSrgb8(linear.y()),
            r3::linearToSrgb8(linear.z()),
        };
    }

    int distance(Rgb const& a, Rgb const& b)
    {
        return std::max({
                std::abs(a[0] - b[0]),
                std::abs(a[1] - b[1]),
                std::abs(a[2] - b[2]) });
    }

    // The channel of c that clearly dominates the other two, or -1.
    int dominant(Rgb const& c)
    {
        for (int i = 0; i < 3; ++i)
        {
            int const other = std::max(c[(i + 1) % 3], c[(i + 2) % 3]);
            if (c[i] > other + 40)
            {
                return i;
            }
        }
        return -1;
    }

    struct Checker
    {
        ase::ReadbackImage const& image;
        r3::View const& view;
        bool failed = false;

        void report(std::string const& name, bool ok, std::string details)
        {
            std::cout << "check " << name << ": " << (ok ? "PASS" : "FAIL")
                << " " << details << "\n";
            failed = failed || !ok;
        }

        std::optional<Rgb> at(ase::Vector3f const& point, std::string& where)
        {
            auto const pixel = r3::projectToPixel(view, point);
            if (!pixel)
            {
                where = "behind the eye";
                return std::nullopt;
            }

            int const x = static_cast<int>(std::floor(pixel->x()));
            int const y = static_cast<int>(std::floor(pixel->y()));
            std::ostringstream s;
            s << "at " << x << "," << y;
            where = s.str();
            if (x < 0 || y < 0 || x >= image.size.x() || y >= image.size.y())
            {
                where += " outside the image";
                return std::nullopt;
            }
            return pixelAt(image, x, y);
        }

        void dominates(
                std::string const& name,
                ase::Vector3f const& point,
                int channel)
        {
            std::string where;
            auto const c = at(point, where);
            report(
                    name,
                    c && dominant(*c) == channel,
                    where + (c ? " " + format(*c) : ""));
        }
    };

    struct Scene
    {
        r3::Source<r3::Camera> camera = r3::constant(r3::Camera());
        r3::Environment environment;
        r3::ProviderList providers;
        std::function<void(Checker&, r3::Time)> check;
        bool animated = false;
    };

    // A timed out snapshot leaves the context unusable, and destroying the
    // pass or the context could block on the hung render thread.
    ase::ReadbackImage snapshotOrExit(
            ase::RenderContext& context,
            r3::Pass& pass,
            ase::Vector2i size,
            r3::Time time)
    {
        try
        {
            return r3::snapshot(context, pass, size, time);
        }
        catch (r3::SnapshotTimeout const& e)
        {
            std::cerr << "r3shot: " << e.what() << "\n";
            std::cout.flush();
            std::cerr.flush();
            std::_Exit(1);
        }
    }

    void checkBackground(Checker& checker, r3::Environment const& environment)
    {
        Rgb const background = srgb(environment.background);
        Rgb const corner = pixelAt(checker.image, 0, 0);
        checker.report(
                "background",
                distance(corner, background) <= 2,
                "top-left " + format(corner) + " expected "
                + format(background));
    }

    void checkBoxes(
            Checker& checker,
            std::vector<r3::Box> const& boxes,
            r3::Environment const& environment)
    {
        ase::ReadbackImage const& image = checker.image;
        Rgb const background = srgb(environment.background);
        checkBackground(checker, environment);

        int const w = image.size.x();
        int const h = image.size.y();
        Rgb const bottom = pixelAt(image, w / 2, h - 1);
        checker.report(
                "ground-below",
                distance(bottom, background) > 10,
                "bottom-centre " + format(bottom));

        size_t covered = 0;
        for (int y = 0; y < h; ++y)
        {
            for (int x = 0; x < w; ++x)
            {
                if (distance(pixelAt(image, x, y), background) > 6)
                {
                    ++covered;
                }
            }
        }
        double const coverage = static_cast<double>(covered) / (w * h);
        checker.report(
                "coverage",
                coverage > 0.01 && coverage < 0.9,
                std::to_string(coverage));

        r3::Box const& red = boxes[0];
        r3::Box const& blue = boxes[2];
        r3::Box const& yellow = boxes[3];
        ase::Vector3f const up(0.0f, 1.0f, 0.0f);

        checker.dominates("red-box", red.center, 0);
        checker.dominates("green-box", boxes[1].center, 1);
        checker.dominates(
                "blue-box",
                blue.center + up * (blue.size.y() / 2.0f),
                2);

        std::string where;
        auto const top = checker.at(
                yellow.center + up * (yellow.size.y() / 2.0f),
                where);
        checker.report(
                "yellow-box",
                top && (*top)[0] > (*top)[2] + 60
                && (*top)[1] > (*top)[2] + 60,
                where + (top ? " " + format(*top) : ""));

        std::string topWhere;
        std::string sideWhere;
        auto const redTop = checker.at(
                red.center + up * (red.size.y() / 2.0f),
                topWhere);
        auto const redSide = checker.at(
                red.center + ase::Vector3f(0.0f, 0.0f, red.size.z() / 2.0f),
                sideWhere);
        checker.report(
                "faces-differ",
                redTop && redSide && distance(*redTop, *redSide) > 15,
                "top " + topWhere + (redTop ? " " + format(*redTop) : "")
                + " side " + sideWhere
                + (redSide ? " " + format(*redSide) : ""));

        // The yellow box stands behind the blue one on the line of sight
        // through the blue box's centre and is drawn after it.
        checker.dominates("depth-order", blue.center, 2);
    }

    Scene boxesScene()
    {
        r3::Camera camera;
        camera.position = ase::Vector3f(6.0f, 4.5f, 11.0f);
        camera.target = ase::Vector3f(0.0f, 0.8f, 0.0f);

        std::vector<r3::Box> const boxes = {
            box(ase::Vector3f(-3.0f, 1.0f, 0.0f),
                    ase::Vector3f(1.6f, 2.0f, 1.6f),
                    ase::Vector3f(0.8f, 0.12f, 0.08f)),
            box(ase::Vector3f(-0.8f, 0.5f, -2.5f),
                    ase::Vector3f(1.0f, 1.0f, 1.0f),
                    ase::Vector3f(0.15f, 0.65f, 0.15f),
                    0.5f),
            box(ase::Vector3f(2.4f, 0.6f, 2.4f),
                    ase::Vector3f(1.2f, 1.2f, 1.2f),
                    ase::Vector3f(0.1f, 0.25f, 0.85f),
                    0.3f),
            box(ase::Vector3f(1.85f, 1.0f, 1.08f),
                    ase::Vector3f(0.6f, 2.0f, 0.6f),
                    ase::Vector3f(0.9f, 0.75f, 0.1f)),
        };

        Scene scene;
        scene.camera = r3::constant(camera);
        scene.providers = {
            r3::ground(r3::constant(r3::Ground())),
            r3::boxes(r3::constant(boxes)),
        };
        r3::Environment const environment = scene.environment;
        scene.check = [boxes, environment](Checker& checker, r3::Time)
        {
            checkBoxes(checker, boxes, environment);
        };
        return scene;
    }

    void checkMoved(Checker& checker, ase::ReadbackImage const& previous)
    {
        ase::ReadbackImage const& image = checker.image;
        int const w = image.size.x();
        int const h = image.size.y();
        size_t changed = 0;
        for (int y = 0; y < h; ++y)
        {
            for (int x = 0; x < w; ++x)
            {
                if (distance(pixelAt(image, x, y), pixelAt(previous, x, y))
                        > 6)
                {
                    ++changed;
                }
            }
        }
        double const fraction = static_cast<double>(changed) / (w * h);
        checker.report(
                "moved",
                fraction > 0.005,
                std::to_string(fraction) + " of the pixels changed");
    }

    ase::Vector3f boneMiddle(r3::Pose const& pose, int bone, float length)
    {
        r3::BonePose const& b = pose.bones[bone];
        return b.origin
            + b.rotation * ase::Vector3f(length / 2.0f, 0.0f, 0.0f);
    }

    void checkSkeleton(
            Checker& checker,
            r3::Pose const& pose,
            r3::Environment const& environment)
    {
        checkBackground(checker, environment);

        auto const side = [&](
                std::string const& name,
                int bone,
                float length,
                bool blue)
        {
            std::string where;
            auto const c = checker.at(boneMiddle(pose, bone, length), where);
            int const margin = c ? ((*c)[2] - (*c)[0]) * (blue ? 1 : -1) : 0;
            bool const ok = c && margin > 20;
            checker.report(name, ok, where + (c ? " " + format(*c) : ""));
        };
        side("left-thigh", LeftThigh, thighLength, true);
        side("left-shank", LeftShank, shankLength, true);
        side("right-thigh", RightThigh, thighLength, false);
        side("right-shank", RightShank, shankLength, false);

        std::string where;
        auto const torso = checker.at(
                boneMiddle(pose, Torso, torsoLength),
                where);
        checker.report(
                "torso",
                torso && dominant(*torso) == -1
                && distance(*torso, srgb(environment.background)) > 30,
                where + (torso ? " " + format(*torso) : ""));
    }

    Scene skeletonScene()
    {
        r3::Source<r3::Pose> const pose = r3::trajectory(
                r3::constant(walkTrack()),
                r3::constant(r3::Playback()));

        Scene scene;
        scene.camera = r3::map(
                [](r3::Time, r3::Pose const& walker)
                {
                    r3::Camera camera;
                    float const x = walker.bones.empty()
                        ? 0.0f
                        : walker.bones[Torso].origin.x();
                    camera.target = ase::Vector3f(x, 0.9f, 0.0f);
                    camera.position = camera.target
                        + ase::Vector3f(2.6f, 0.4f, 1.5f);
                    return camera;
                },
                pose);
        scene.providers = {
            r3::ground(r3::constant(r3::Ground())),
            r3::skeleton(bipedShape(), pose),
        };
        scene.animated = true;
        r3::Environment const environment = scene.environment;
        scene.check = [pose, environment](Checker& checker, r3::Time time)
        {
            checkSkeleton(checker, pose.read(time), environment);
        };
        return scene;
    }

    void checkCrowd(
            Checker& checker,
            std::vector<r3::Box> const& boxes,
            std::vector<r3::Pose> const& walkers,
            r3::Environment const& environment)
    {
        checkBackground(checker, environment);

        ase::Vector3f const up(0.0f, 1.0f, 0.0f);
        for (size_t i : { 0, 1, 95, 96, 97, 191, 192, 290, 383, 384, 399 })
        {
            r3::Box const& b = boxes[i];
            checker.dominates(
                    "field-box-" + std::to_string(i),
                    b.center + up * (b.size.y() / 2.0f),
                    static_cast<int>(i % 3));
        }

        for (size_t w = 0; w < walkers.size(); ++w)
        {
            std::string where;
            auto const torso = checker.at(
                    boneMiddle(walkers[w], Torso, torsoLength),
                    where);
            checker.report(
                    "walker-" + std::to_string(w),
                    torso && dominant(*torso) == -1
                    && distance(*torso, srgb(environment.background)) > 30,
                    where + (torso ? " " + format(*torso) : ""));
        }
    }

    Scene crowdScene()
    {
        r3shot::Crowd const crowd =
            r3shot::makeCrowd(r3::map([](r3::Time time) { return time; }));

        Scene scene;
        scene.camera = r3::constant(crowd.camera);
        scene.providers = crowd.providers;
        scene.animated = true;
        r3::Environment const environment = scene.environment;
        scene.check = [crowd, environment](Checker& checker, r3::Time time)
        {
            checkCrowd(checker, crowd.boxes, crowd.walkers(time), environment);
        };
        return scene;
    }

    void checkMarks(
            Checker& checker,
            ase::Vector3f const& shadowCenter,
            ase::Vector3f const& lit)
    {
        checker.dominates("point-mark", ase::Vector3f(2.0f, 0.5f, 1.0f), 1);
        checker.dominates("line-mark", ase::Vector3f(-2.5f, 1.0f, 1.0f), 2);

        std::string inside;
        std::string outside;
        auto const shade = checker.at(shadowCenter, inside);
        auto const floor = checker.at(lit, outside);
        bool const ok = shade && floor
            && (*shade)[0] + 8 < (*floor)[0]
            && (*shade)[1] + 8 < (*floor)[1]
            && (*shade)[2] + 8 < (*floor)[2]
            && (*shade)[1] > (*floor)[1] / 3;
        checker.report(
                "flat-shadow",
                ok,
                inside + (shade ? " " + format(*shade) : "") + " vs "
                    + outside + (floor ? " " + format(*floor) : ""));
    }

    Scene marksScene()
    {
        r3::Camera camera;
        camera.position = ase::Vector3f(0.0f, 4.0f, 7.0f);
        camera.target = ase::Vector3f(0.0f, 0.5f, 0.0f);

        ase::Vector3f const center(0.0f, 1.2f, 0.0f);
        std::vector<r3::Box> const boxes = {
            box(center,
                    ase::Vector3f(0.8f, 0.8f, 0.8f),
                    ase::Vector3f(0.8f, 0.12f, 0.08f)),
        };

        r3::Mark point;
        point.a = ase::Vector3f(2.0f, 0.5f, 1.0f);
        point.width = 0.5f;
        point.color = ase::Vector3f(0.1f, 0.8f, 0.1f);
        r3::Mark line;
        line.kind = r3::Mark::Kind::Line;
        line.a = ase::Vector3f(-2.5f, 0.2f, 1.0f);
        line.b = ase::Vector3f(-2.5f, 1.8f, 1.0f);
        line.width = 0.15f;
        line.color = ase::Vector3f(0.1f, 0.2f, 0.9f);

        Scene scene;
        r3::FlatShadow shadow;
        shadow.lightDirection = scene.environment.lightDirection;
        auto const caster = r3::boxes(r3::constant(boxes));
        scene.camera = r3::constant(camera);
        scene.providers = {
            r3::ground(r3::constant(r3::Ground())),
            caster,
            r3::flatShadow({ caster }, r3::constant(shadow)),
            r3::marks(r3::constant(std::vector<r3::Mark>{ point, line })),
        };

        ase::Matrix4f const flatten = r3::flatShadowMatrix(
                shadow.lightDirection,
                shadow.height);
        ase::Vector3f const shadowCenter =
            (flatten * center.homogeneous()).head<3>();
        ase::Vector3f const lit =
            shadowCenter + ase::Vector3f(2.0f, 0.0f, 0.0f);
        scene.check = [shadowCenter, lit](Checker& checker, r3::Time)
        {
            checkMarks(checker, shadowCenter, lit);
        };
        return scene;
    }

    std::optional<Scene> makeScene(std::string const& name)
    {
        if (name == "boxes")
        {
            return boxesScene();
        }
        if (name == "skeleton")
        {
            return skeletonScene();
        }
        if (name == "crowd")
        {
            return crowdScene();
        }
        if (name == "marks")
        {
            return marksScene();
        }
        return std::nullopt;
    }

    std::vector<std::string> split(std::string const& text)
    {
        std::vector<std::string> parts;
        std::istringstream s(text);
        std::string part;
        while (std::getline(s, part, ','))
        {
            parts.push_back(part);
        }
        return parts;
    }

    std::optional<Options> parse(int argc, char** argv)
    {
        Options options;
        for (int i = 1; i < argc; ++i)
        {
            std::string const arg = argv[i];
            bool const hasValue = i + 1 < argc;
            if (arg == "--check")
            {
                options.check = true;
            }
            else if (arg == "--scene" && hasValue)
            {
                std::string const scene = argv[++i];
                options.scenes = scene == "all"
                    ? std::vector<std::string>{
                        "boxes",
                        "skeleton",
                        "crowd",
                        "marks",
                    }
                    : split(scene);
            }
            else if (arg == "--size" && hasValue)
            {
                int w = 0;
                int h = 0;
                char x = 0;
                std::istringstream s(argv[++i]);
                if (!(s >> w >> x >> h) || x != 'x' || w <= 0 || h <= 0)
                {
                    return std::nullopt;
                }
                options.size = ase::Vector2i(w, h);
            }
            else if (arg == "--times" && hasValue)
            {
                options.times.clear();
                for (auto const& t : split(argv[++i]))
                {
                    options.times.push_back(std::stof(t));
                }
            }
            else if (arg == "--out" && hasValue)
            {
                options.out = argv[++i];
            }
            else
            {
                return std::nullopt;
            }
        }
        if (!options.out && !options.check)
        {
            options.out = ".";
        }
        return options;
    }

    int run(Options const& options)
    {
        btl::RunLoop loop;
        auto platform = ase::makeDefaultPlatform(loop);
        auto context = platform.makeRenderContext();
        if (!context.canReadback())
        {
            std::cerr << "r3shot: this context cannot read pixels back\n";
            return 2;
        }

        bool failed = false;
        for (auto const& name : options.scenes)
        {
            auto const scene = makeScene(name);
            if (!scene)
            {
                std::cerr << "r3shot: unknown scene " << name << "\n";
                return 2;
            }

            r3::ForwardPass pass(
                    scene->camera,
                    scene->providers,
                    scene->environment);

            std::optional<ase::ReadbackImage> previous;

            for (float seconds : options.times)
            {
                auto const time = std::chrono::duration_cast<r3::Time>(
                        std::chrono::duration<float>(seconds));
                auto const image = snapshotOrExit(
                        context,
                        pass,
                        options.size,
                        time);

                if (options.out)
                {
                    std::string const path = *options.out + "/" + name + "-"
                        + std::to_string(std::lround(seconds * 1000.0f))
                        + "ms.ppm";
                    r3::writePpm(path, image);
                    std::cout << "wrote " << path << "\n";
                }

                if (options.check)
                {
                    r3::View const view = r3::makeView(
                            scene->camera.read(time),
                            options.size);
                    Checker checker{ image, view };
                    scene->check(checker, time);
                    if (scene->animated && previous)
                    {
                        checkMoved(checker, *previous);
                    }
                    failed = failed || checker.failed;
                }
                previous = image;
            }

            pass.release();
        }

        return failed ? 1 : 0;
    }
} // anonymous namespace

int main(int argc, char** argv)
{
    auto const options = parse(argc, argv);
    if (!options)
    {
        std::cerr << "usage: r3shot [--scene boxes|skeleton|crowd|all]"
            " [--size WxH] [--times S,S,...] [--out DIR] [--check]\n";
        return 2;
    }

    try
    {
        return run(*options);
    }
    catch (std::exception const& e)
    {
        std::cerr << "r3shot: " << e.what() << "\n";
        return 1;
    }
}
