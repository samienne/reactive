// Plays a synthanim trajectory file as an r3 skeleton in a bqui window, or
// renders chosen times to images without a window (--shot). --scene crowd
// shows the r3shot crowd instead of a trajectory. --rollouts adds faint
// candidate skeletons replayed from a rollout log of the same search; a
// rollout that does not replay is left out with a warning, and without any
// ghost the trajectory is shown alone. The centre of mass and foot contacts
// are marked and the skeleton casts a flat shadow unless --no-marks or
// --no-shadow turns them off; in the window M and S toggle them, and - and +
// show fewer or more ghosts. A track that does not loop pauses at its end;
// Play there starts it again from the beginning.

#include "scene.h"
#include "trajfile.h"

#include <bqui/widget/button.h>
#include <bqui/widget/hbox.h>
#include <bqui/widget/label.h>
#include <bqui/widget/renderview.h>
#include <bqui/widget/vbox.h>
#include <bqui/modifier/onkeyevent.h>
#include <bqui/modifier/onpointerdown.h>
#include <bqui/modifier/onpointermove.h>

#include <bqui/window.h>
#include <bqui/app.h>

#include <bq/signal/constant.h>
#include <bq/signal/input.h>

#include <r3/content.h>
#include <r3/driver.h>
#include <r3/playback.h>
#include <r3/snapshot.h>

#include <r3ui/view.h>

#include <ase/platform.h>
#include <ase/rendercontext.h>

#include <btl/runloop.h>

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace bqui;

namespace
{
    struct Options
    {
        std::string traj;
        std::string scene;
        std::string rollouts;
        int window = 0;
        int ghosts = 8;
        animview::SceneOptions sceneOptions;
        bool shot = false;
        std::vector<double> times;
        int strip = 0;
        ase::Vector2i size = ase::Vector2i(800, 450);
        std::string out = ".";
    };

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

    std::optional<double> number(std::string const& text)
    {
        std::istringstream s(text);
        double value = 0.0;
        std::string rest;
        if (!(s >> value) || s >> rest)
        {
            return std::nullopt;
        }
        return value;
    }

    std::optional<int> integer(std::string const& text, int low, int high)
    {
        std::istringstream s(text);
        int value = 0;
        std::string rest;
        if (!(s >> value) || s >> rest || value < low || value > high)
        {
            return std::nullopt;
        }
        return value;
    }

    std::optional<Options> parse(int argc, char** argv)
    {
        Options options;
        bool ghostFlags = false;
        for (int i = 1; i < argc; ++i)
        {
            std::string const arg = argv[i];
            bool const hasValue = i + 1 < argc;
            if (arg == "--shot")
            {
                options.shot = true;
            }
            else if (arg == "--no-marks")
            {
                options.sceneOptions.marks = false;
            }
            else if (arg == "--no-shadow")
            {
                options.sceneOptions.shadow = false;
            }
            else if (arg == "--traj" && hasValue)
            {
                options.traj = argv[++i];
            }
            else if (arg == "--scene" && hasValue)
            {
                options.scene = argv[++i];
                if (options.scene != "crowd")
                {
                    return std::nullopt;
                }
            }
            else if (arg == "--times" && hasValue)
            {
                for (auto const& t : split(argv[++i]))
                {
                    auto const value = number(t);
                    if (!value)
                    {
                        return std::nullopt;
                    }
                    options.times.push_back(*value);
                }
            }
            else if (arg == "--rollouts" && hasValue)
            {
                options.rollouts = argv[++i];
            }
            else if (arg == "--window" && hasValue)
            {
                auto const value = integer(argv[++i], 0, INT_MAX);
                if (!value)
                {
                    return std::nullopt;
                }
                options.window = *value;
                ghostFlags = true;
            }
            else if (arg == "--ghosts" && hasValue)
            {
                auto const value = integer(argv[++i], 1, 64);
                if (!value)
                {
                    return std::nullopt;
                }
                options.ghosts = *value;
                ghostFlags = true;
            }
            else if (arg == "--strip" && hasValue)
            {
                auto const value = integer(argv[++i], 1, 64);
                if (!value)
                {
                    return std::nullopt;
                }
                options.strip = *value;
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
            else if (arg == "--out" && hasValue)
            {
                options.out = argv[++i];
            }
            else
            {
                return std::nullopt;
            }
        }
        if (options.traj.empty() == options.scene.empty())
        {
            return std::nullopt;
        }
        if (!options.rollouts.empty() && options.traj.empty())
        {
            return std::nullopt;
        }
        if (ghostFlags && options.rollouts.empty())
        {
            return std::nullopt;
        }
        if (options.shot && options.times.empty() && options.strip == 0)
        {
            options.times.push_back(0.0);
        }
        return options;
    }

    r3::Time toTime(double seconds)
    {
        return r3::Time(std::llround(seconds * 1e6));
    }

    // Places images side by side; all have the same size.
    ase::ReadbackImage sideBySide(std::vector<ase::ReadbackImage> const& images)
    {
        ase::Vector2i const size = images.front().size;
        size_t const row = static_cast<size_t>(size.x()) * 4;
        ase::ReadbackImage strip;
        strip.size = ase::Vector2i(
                size.x() * static_cast<int>(images.size()),
                size.y());
        strip.pixels.resize(row * images.size() * size.y());
        for (size_t i = 0; i < images.size(); ++i)
        {
            for (int y = 0; y < size.y(); ++y)
            {
                std::memcpy(
                        strip.pixels.data() + (y * images.size() + i) * row,
                        images[i].pixels.data() + y * row,
                        row);
            }
        }
        return strip;
    }

    using MakeScene = std::function<animview::Scene(
            r3::Source<r3::Playback>,
            r3::Source<animview::Orbit>,
            bq::signal::AnySignal<animview::SceneOptions>,
            bq::signal::AnySignal<std::vector<int>>)>;

    // Renders on a context of the default platform without a window. The
    // playback never loops so the end time shows the last pose.
    int shot(
            Options const& options,
            MakeScene const& makeScene,
            animview::Orbit const& orbit,
            std::vector<int> const& rollouts,
            double begin,
            double end)
    {
        btl::RunLoop loop;
        auto platform = ase::makeDefaultPlatform(loop);
        auto context = platform.makeRenderContext();
        if (!context.canReadback())
        {
            std::cerr << "animview: this context cannot read pixels back\n";
            return 2;
        }

        r3::Playback playback;
        playback.loop = false;
        animview::Scene const scene = makeScene(
                r3::constant(playback),
                r3::constant(orbit),
                bq::signal::constant(options.sceneOptions),
                bq::signal::constant(rollouts));
        r3::Driver const driver(animview::forward(scene));
        r3::ForwardPass pass(driver.slot());

        auto const render = [&](double seconds)
        {
            try
            {
                return r3::snapshot(
                        context,
                        pass,
                        options.size,
                        toTime(seconds));
            }
            catch (r3::SnapshotTimeout const& e)
            {
                // Destroying the pass or the context could block on the
                // hung render thread.
                std::cerr << "animview: " << e.what() << "\n";
                std::cout.flush();
                std::cerr.flush();
                std::_Exit(1);
            }
        };

        for (double seconds : options.times)
        {
            std::string const path = options.out + "/animview-"
                + std::to_string(std::lround(seconds * 1000.0)) + "ms.ppm";
            r3::writePpm(path, render(seconds));
            std::cout << "wrote " << path << "\n";
        }

        if (options.strip > 0)
        {
            std::vector<ase::ReadbackImage> images;
            for (int i = 0; i < options.strip; ++i)
            {
                double const f = options.strip == 1
                    ? 0.0
                    : static_cast<double>(i) / (options.strip - 1);
                images.push_back(render(begin + f * (end - begin)));
            }
            std::string const path = options.out + "/animview-strip.ppm";
            r3::writePpm(path, sideBySide(images));
            std::cout << "wrote " << path << "\n";
        }

        pass.release();
        return 0;
    }

    void printGhosts(int window, std::vector<animview::Ghost> const& ghosts)
    {
        animview::Ghost const& first = ghosts.front();
        double const start = first.states.front().time;
        std::cout << "window " << window << ": " << ghosts.size()
            << " ghosts from " << start << " s, costs";
        for (animview::Ghost const& ghost : ghosts)
        {
            std::cout << " " << ghost.cost;
            if (ghost.fell)
            {
                std::cout << " (fell)";
            }
        }
        std::cout << "\n";
    }

    widget::AnyWidget textButton(
            std::string text,
            std::function<void()> onClick)
    {
        return widget::button(
                std::move(text),
                bq::signal::constant(std::move(onClick)));
    }

    int runWindow(
            MakeScene const& makeScene,
            animview::Orbit orbit,
            animview::SceneOptions sceneOptions,
            std::vector<int> const& rollouts)
    {
        r3::PlaybackControl control{ r3::Playback() };
        r3::MutableSource<animview::Orbit> orbitSource(orbit);
        auto options = bq::signal::makeInput(sceneOptions);
        auto shown = bq::signal::makeInput(rollouts);
        size_t ghostCount = rollouts.size();
        animview::Scene const scene = makeScene(
                control.source(),
                orbitSource.source(),
                options.signal,
                shown.signal);
        r3::Time const begin = scene.begin;
        r3::Time const end = scene.end;
        control.change([begin](r3::Playback p, r3::Time now)
            {
                return r3::scrub(p, now, begin);
            });

        auto const ended = [begin, end](r3::Playback const& p, r3::Time now)
        {
            return p.playing && r3::atEnd(p, now, begin, end);
        };
        auto const stopAtEnd = [ended, begin, end](
                r3::Playback p,
                r3::Time now)
        {
            return ended(p, now) ? r3::pause(p, now, begin, end) : p;
        };
        r3::Source<r3::Playback> const playbackReader = control.source();
        r3ui::ViewOptions viewOptions;
        viewOptions.beforeFrame = [&control, playbackReader, ended, stopAtEnd](
                r3::Time now)
        {
            control.apply(now);
            if (ended(playbackReader.read(now), now))
            {
                control.change(stopAtEnd);
                control.apply(now);
            }
            return playbackReader.read(now).playing;
        };
        r3ui::View view(animview::forward(scene), std::move(viewOptions));

        auto const change = [&control, &view](
                r3::PlaybackControl::Change f)
        {
            control.change(std::move(f));
            view.requestFrame();
        };
        auto const setOrbit = [&orbit, &orbitSource, &view]()
        {
            orbitSource.set(orbit);
            view.requestFrame();
        };
        auto const step = [change, begin, end](double seconds)
        {
            change([seconds, begin, end](r3::Playback p, r3::Time now)
                {
                    r3::Time const t = r3::playbackTime(p, now, begin, end);
                    return r3::pause(
                            r3::scrub(p, now, t + toTime(seconds)),
                            now,
                            begin,
                            end);
                });
        };
        auto const onPlay = [change, begin, end]()
        {
            change([begin, end](r3::Playback p, r3::Time now)
                {
                    if (p.playing)
                    {
                        return r3::pause(p, now, begin, end);
                    }
                    if (r3::atEnd(p, now, begin, end))
                    {
                        return r3::play(r3::scrub(p, now, begin), now);
                    }
                    return r3::play(p, now);
                });
        };
        auto const onRestart = [change, begin]()
        {
            change([begin](r3::Playback p, r3::Time now)
                {
                    return r3::scrub(p, now, begin);
                });
        };
        auto const scaleSpeed = [change, begin, end](double factor)
        {
            change([factor, begin, end](r3::Playback p, r3::Time now)
                {
                    return r3::setSpeed(p, now, p.speed * factor, begin, end);
                });
        };
        auto const onLoop = [change, begin, end]()
        {
            change([begin, end](r3::Playback p, r3::Time now)
                {
                    return r3::setLoop(p, now, !p.loop, begin, end);
                });
        };
        auto const onFollow = [&orbit, setOrbit]()
        {
            orbit.follow = !orbit.follow;
            setOrbit();
        };
        auto const onZoomIn = [&orbit, setOrbit]()
        {
            orbit.distance = std::max(orbit.distance * 0.8f, 1.0f);
            setOrbit();
        };
        auto const onZoomOut = [&orbit, setOrbit]()
        {
            orbit.distance = std::min(orbit.distance * 1.25f, 40.0f);
            setOrbit();
        };

        auto const onMarks = [&sceneOptions, &options]()
        {
            sceneOptions.marks = !sceneOptions.marks;
            options.handle.set(sceneOptions);
        };
        auto const onShadow = [&sceneOptions, &options]()
        {
            sceneOptions.shadow = !sceneOptions.shadow;
            options.handle.set(sceneOptions);
        };
        auto const showGhosts = [&shown, &rollouts](size_t count)
        {
            shown.handle.set(std::vector<int>(
                        rollouts.begin(),
                        rollouts.begin() + count));
        };
        auto const onFewer = [&ghostCount, showGhosts]()
        {
            if (ghostCount > 0)
            {
                showGhosts(--ghostCount);
            }
        };
        auto const onMore = [&ghostCount, &rollouts, showGhosts]()
        {
            if (ghostCount < rollouts.size())
            {
                showGhosts(++ghostCount);
            }
        };
        auto const onKey = [onMarks, onShadow, onFewer, onMore](
                ase::KeyEvent const& e)
        {
            if (!e.isDown())
            {
                return InputResult::unhandled;
            }
            switch (e.getKey())
            {
            case ase::KeyCode::m:
                onMarks();
                return InputResult::handled;
            case ase::KeyCode::s:
                onShadow();
                return InputResult::handled;
            case ase::KeyCode::minus:
                onFewer();
                return InputResult::handled;
            case ase::KeyCode::plus:
            case ase::KeyCode::equal:
                onMore();
                return InputResult::handled;
            default:
                return InputResult::unhandled;
            }
        };

        auto onDown = [](PointerButtonEvent const& e)
        {
            return e.button == 1 ? EventResult::possible : EventResult::reject;
        };
        auto onMove = [&orbit, setOrbit](ase::PointerMoveEvent const& e)
        {
            orbit.yaw -= e.rel.x() * 0.01f;
            orbit.pitch = std::clamp(
                    orbit.pitch + e.rel.y() * 0.01f,
                    -0.2f,
                    1.5f);
            setOrbit();
            return EventResult::accept;
        };

        auto controls = widget::vbox({
                textButton("Play / pause", onPlay),
                textButton("Restart", onRestart),
                textButton("<< 0.05 s", [step]() { step(-0.05); }),
                textButton(">> 0.05 s", [step]() { step(0.05); }),
                textButton("Slower", [scaleSpeed]() { scaleSpeed(0.5); }),
                textButton("Faster", [scaleSpeed]() { scaleSpeed(2.0); }),
                textButton("Loop on / off", onLoop),
                textButton("Follow on / off", onFollow),
                textButton("Zoom in", onZoomIn),
                textButton("Zoom out", onZoomOut),
                textButton("Marks on / off (M)", onMarks),
                textButton("Shadow on / off (S)", onShadow),
                textButton("Fewer ghosts (-)", onFewer),
                textButton("More ghosts (+)", onMore),
                });

        auto content = widget::vbox({
                widget::label(std::string("animview: drag to orbit")),
                widget::hbox({
                        view.widget()
                            | modifier::onPointerDown(onDown)
                            | modifier::onPointerMove(onMove),
                        std::move(controls),
                        }),
                })
            | modifier::onKeyEvent(onKey);

        App app;
        return app.addWindow(
                    bqui::window(
                        bq::signal::constant<std::string>("animview")),
                    std::move(content))
            .run();
    }
} // anonymous namespace

int main(int argc, char** argv)
{
    auto const options = parse(argc, argv);
    if (!options)
    {
        std::cerr << "usage: animview (--traj FILE"
            " [--rollouts LOG [--window W] [--ghosts K]]"
            " [--no-marks] [--no-shadow] | --scene crowd)"
            " [--shot [--times S,S,...] [--strip N] [--size WxH]"
            " [--out DIR]]\n";
        return 2;
    }

    try
    {
        if (!options->scene.empty())
        {
            MakeScene const crowd = [](
                    r3::Source<r3::Playback> playback,
                    r3::Source<animview::Orbit> orbit,
                    bq::signal::AnySignal<animview::SceneOptions>,
                    bq::signal::AnySignal<std::vector<int>>)
            {
                return animview::makeCrowdScene(playback, orbit);
            };
            animview::Orbit const orbit = animview::crowdOrbit();
            return options->shot
                ? shot(*options, crowd, orbit, {}, 0.0, 12.0)
                : runWindow(crowd, orbit, options->sceneOptions, {});
        }

        std::string error;
        auto const trajectory = animview::readTrajectory(options->traj, error);
        if (!trajectory)
        {
            std::cerr << "animview: " << options->traj << ": " << error
                << "\n";
            return 2;
        }
        std::vector<animview::Ghost> ghosts;
        if (!options->rollouts.empty())
        {
            animview::GhostPick pick = animview::readGhosts(
                    options->rollouts,
                    options->window,
                    options->ghosts);
            for (std::string const& skipped : pick.skipped)
            {
                std::cerr << "animview: warning: " << options->rollouts
                    << ": " << skipped << ", left out\n";
            }
            if (!pick.error.empty())
            {
                std::cerr << "animview: warning: " << options->rollouts
                    << ": " << pick.error << "; showing no ghosts\n";
            }
            ghosts = std::move(pick.ghosts);
            if (!ghosts.empty())
            {
                printGhosts(options->window, ghosts);
            }
        }
        std::vector<int> rollouts;
        for (animview::Ghost const& ghost : ghosts)
        {
            if (std::find(rollouts.begin(), rollouts.end(), ghost.rollout)
                    == rollouts.end())
            {
                rollouts.push_back(ghost.rollout);
            }
        }
        MakeScene const scene = [&trajectory, &ghosts](
                r3::Source<r3::Playback> playback,
                r3::Source<animview::Orbit> orbit,
                bq::signal::AnySignal<animview::SceneOptions> sceneOptions,
                bq::signal::AnySignal<std::vector<int>> shown)
        {
            return animview::makeScene(
                    *trajectory,
                    playback,
                    orbit,
                    ghosts,
                    std::move(shown),
                    std::move(sceneOptions));
        };
        return options->shot
            ? shot(
                    *options,
                    scene,
                    animview::Orbit(),
                    rollouts,
                    trajectory->states.front().time,
                    trajectory->states.back().time)
            : runWindow(
                    scene,
                    animview::Orbit(),
                    options->sceneOptions,
                    rollouts);
    }
    catch (std::exception const& e)
    {
        std::cerr << "animview: " << e.what() << "\n";
        return 1;
    }
}
