#include <bqui/app.h>
#include <bqui/window.h>
#include <bqui/withanimation.h>
#include <bqui/widget/introspection.h>
#include <bqui/widget/label.h>
#include <bqui/widget/vbox.h>
#include <bqui/modifier/transition.h>

#include <bq/signal/collection.h>
#include <bq/signal/collectionsignal.h>
#include <bq/signal/input.h>
#include <bq/signal/signal.h>
#include <bq/signal/signalcontext.h>
#include <bq/signal/wrap.h>

#include <ase/platform.h>
#include <ase/cursor.h>
#include <ase/dummyplatform.h>
#include <ase/dummywindow.h>
#include <ase/rendercontext.h>
#include <ase/window.h>
#include <ase/pointerbuttonevent.h>
#include <ase/keyevent.h>

#include "apptestsupport.h"

#include <btl/runloop.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

using namespace bqui;
using namespace bqui::widget;

namespace
{
    // The dummy platform's default refresh period.
    constexpr std::chrono::microseconds kDummyPeriod{ 16667 };

    // A ~60fps step. The exact value is immaterial to these tests, which assert
    // the run completes cleanly, not its timing.
    constexpr std::chrono::microseconds kFrameStep = kDummyPeriod;

    // A quiescing frame is the last tick the loop runs until it is woken,
    // so a test that ends on one stops the loop from it.
    void stopLoop(btl::RunLoop& loop)
    {
        loop.post([](btl::RunLoop::Controller& controller)
                {
                    controller.stop();
                });
    }

    using Clock = std::chrono::steady_clock;

    // Delivers the vblanks of a grid from the loop's own thread while the
    // loop waits for them: on each timer firing, the latest grid point at or
    // before it. Stops the loop after ten seconds so a test cannot hang.
    class LoopVblanks
    {
    public:
        LoopVblanks(btl::RunLoop& loop,
                ase::DummyPlatform& dummy,
                Clock::time_point origin,
                std::chrono::microseconds period) :
            dummy_(dummy),
            origin_(origin),
            period_(period)
        {
            loop.post([this](btl::RunLoop::Controller& controller)
                    {
                        deadline_ = controller.addTimer(
                                std::chrono::seconds(10),
                                [](btl::RunLoop::Controller& c)
                                {
                                    ADD_FAILURE() << "the test timed out";
                                    c.stop();
                                });
                        fire(controller);
                    });
        }

        std::optional<Clock::time_point> lastWake() const
        {
            return lastWake_;
        }

    private:
        void fire(btl::RunLoop::Controller& controller)
        {
            timer_.detach();

            auto now = Clock::now();
            auto latest = origin_ + (now - origin_) / period_ * period_;
            if (dummy_.areVblankWakesOn() && latest != lastWake_)
            {
                lastWake_ = latest;
                dummy_.vblank(latest);
            }

            timer_ = controller.addTimer(
                    std::chrono::ceil<std::chrono::microseconds>(
                        latest + period_ - now),
                    [this](btl::RunLoop::Controller& c)
                    {
                        fire(c);
                    });
        }

        ase::DummyPlatform& dummy_;
        Clock::time_point origin_;
        std::chrono::microseconds period_;
        std::optional<Clock::time_point> lastWake_;
        btl::RunLoop::Timer timer_;
        btl::RunLoop::Timer deadline_;
    };

    // Runs `onWakesOn` on the loop thread each time the loop turns its
    // vblank wakes on.
    class WakeWatchingPlatform : public ase::DummyPlatform
    {
    public:
        WakeWatchingPlatform(btl::RunLoop& loop,
                std::function<void()> onWakesOn) :
            DummyPlatform(loop),
            onWakesOn_(std::move(onWakesOn))
        {
        }

    protected:
        void setVblankWakes(bool on) override
        {
            DummyPlatform::setVblankWakes(on);
            if (on)
                onWakesOn_();
        }

    private:
        std::function<void()> onWakesOn_;
    };

    void runScript(AnyWidget content,
            std::function<void(App&, ase::PauseToken&)> script)
    {
        btl::RunLoop loop;
        auto platform = ase::makeDummyPlatform(loop);

        App app;
        app.platform(platform);
        app.addWindow(
                window(bq::signal::constant<std::string>("Test")),
                std::move(content));

        loop.post([&](btl::RunLoop::Controller& controller)
                {
                    auto token = platform.pause();
                    script(app, token);
                    controller.stop();
                });

        app.run();
    }

    std::uint64_t stepUntilNoFrame(App& app, ase::PauseToken& token)
    {
        auto frames = test::FrameDriver::windowFrames(app, 0);
        for (int i = 0; i < 100; ++i)
        {
            token.step(kFrameStep);
            auto now = test::FrameDriver::windowFrames(app, 0);
            if (now == frames)
                return now;
            frames = now;
        }
        ADD_FAILURE() << "the window never stopped drawing";
        return frames;
    }

    struct PauseResult
    {
        std::chrono::microseconds waitedBeforePause{ 0 };
        std::optional<std::chrono::microseconds> advance;
    };

    /** Runs a window that waits `wait` after its first frame, pauses `pauseAt`
     * into that wait for `pauseFor`, and reports how far the frame clock has
     * advanced from the first frame to the first tick after the resume.
     */
    PauseResult pauseDuringAWait(std::chrono::milliseconds wait,
            std::chrono::milliseconds pauseAt,
            std::chrono::milliseconds pauseFor)
    {
        btl::RunLoop loop;
        auto platform = ase::makeDummyPlatform(loop);
        auto context = platform.makeRenderContext();
        auto window = platform.makeWindow(context, ase::Vector2i(200, 100),
                false);

        btl::RunLoop::Timer pause;
        btl::RunLoop::Timer resume;
        std::optional<ase::PauseToken> token;
        bool resumed = false;
        std::chrono::steady_clock::time_point firstFrame;
        std::chrono::microseconds firstFrameTime{ 0 };
        PauseResult result;

        auto pauseNow = [&](btl::RunLoop::Controller& controller)
        {
            result.waitedBeforePause = std::chrono::duration_cast<
                std::chrono::microseconds>(
                        std::chrono::steady_clock::now() - firstFrame);
            token = platform.pause();
            resume = controller.addTimer(pauseFor,
                    [&](btl::RunLoop::Controller&)
                    {
                        resumed = true;
                        token.reset();
                    });
        };

        int frames = 0;
        window.setFrameCallback([&](ase::Frame const& frame)
                -> std::optional<std::chrono::microseconds>
                {
                    if (++frames == 1)
                    {
                        firstFrame = std::chrono::steady_clock::now();
                        firstFrameTime = frame.time;
                        loop.post([&](btl::RunLoop::Controller& controller)
                                {
                                    pause = controller.addTimer(pauseAt,
                                            pauseNow);
                                });
                    }
                    return wait;
                });

        platform.run([&](ase::Frame const& frame)
                {
                    if (!resumed)
                        return true;

                    result.advance = frame.time - firstFrameTime;
                    return false;
                });

        return result;
    }

    using SeenFrame = std::tuple<std::int64_t, std::int64_t, bool>;

    SeenFrame seen(ase::Frame const& frame)
    {
        return { frame.time.count(), frame.dt.count(), frame.continuous };
    }

    using SeenUpdate = std::pair<std::int64_t, bool>;

    // A constant title that records the frame of every update it gets.
    class UpdateRecorder
    {
    public:
        struct DataType
        {
        };

        explicit UpdateRecorder(
                std::shared_ptr<std::vector<SeenUpdate>> updates) :
            updates_(std::move(updates))
        {
        }

        DataType initialize(bq::signal::DataContext&,
                bq::signal::FrameInfo const&) const
        {
            return {};
        }

        bq::signal::SignalResult<std::string> evaluate(
                bq::signal::DataContext&, DataType const&) const
        {
            return bq::signal::SignalResult<std::string>(std::string("Test"));
        }

        bq::signal::UpdateResult update(bq::signal::DataContext&,
                DataType&,
                bq::signal::FrameInfo const& frame)
        {
            updates_->emplace_back(frame.getDeltaTime().count(),
                    frame.isContinuous());
            return { false };
        }

    private:
        std::shared_ptr<std::vector<SeenUpdate>> updates_;
    };

    // The continuity of the first three frames of a window that waits 50 ms
    // between frames, beside a window that animates every period if
    // `withAnimatingWindow`.
    std::vector<bool> delayedFrameContinuity(bool withAnimatingWindow)
    {
        btl::RunLoop loop;
        auto platform = ase::makeDummyPlatform(loop);
        auto context = platform.makeRenderContext();
        auto delayed = platform.makeWindow(context,
                ase::Vector2i(200, 100),
                false);

        std::vector<bool> continuity;
        delayed.setFrameCallback([&](ase::Frame const& frame)
                -> std::optional<std::chrono::microseconds>
                {
                    continuity.push_back(frame.continuous);
                    return std::chrono::milliseconds(50);
                });

        std::optional<ase::Window> animating;
        if (withAnimatingWindow)
        {
            animating.emplace(platform.makeWindow(context,
                    ase::Vector2i(200, 100),
                    false));
            animating->setFrameCallback([](ase::Frame const&)
                    -> std::optional<std::chrono::microseconds>
                    {
                        return std::chrono::microseconds(0);
                    });
        }

        platform.run([&](ase::Frame const&)
                {
                    return continuity.size() < 3;
                });

        return continuity;
    }
} // namespace

TEST(headlessApp, runsAndExitsWithNoWindow)
{
    // A minimal app driven by the headless backend must build, produce a bounded
    // number of frames, and return cleanly without ever opening an OS window.
    // Frames are stepped explicitly, so the run is bounded by construction rather
    // than by the loop's cadence.
    auto widget = label("Headless");

    btl::RunLoop loop;

    App app;
    app.platform(ase::makeDummyPlatform(loop));
    app.addWindow(
            window(bq::signal::constant<std::string>("Test")),
            std::move(widget));

    int result = test::FrameDriver::run(app, loop, 5, kFrameStep);

    EXPECT_EQ(0, result);
}

TEST(headlessApp, introspectionResolvesWithNoWindow)
{
    // Introspection is available headless: build a widget, realise it at a
    // concrete size, and read a resolved snapshot with sane window-space obbs —
    // no platform or window involved at all.
    auto widget = label("Snapshot");

    auto sig = std::move(widget)(BuildParams{})(
                bq::signal::constant(avg::Vector2f(200.0f, 100.0f)))
            .getIntrospection();

    auto node = bq::signal::makeSignalContext(std::move(sig))
        .evaluate<0>().get<0>();

    EXPECT_EQ("Label", node.role);
    EXPECT_GT(node.obb.getSize()[0], 0.0f);
    EXPECT_GT(node.obb.getSize()[1], 0.0f);
}

TEST(headlessApp, injectsEventsThroughTheAbstractWindow)
{
    // Events injected via the abstract ase::Window interface reach the window's
    // callbacks — the uniform, backend-agnostic seam (no GenericWindow in
    // sight). Exercised on the headless window here; every backend delegates
    // identically.
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);

    std::optional<ase::PointerButtonEvent> gotButton;
    window.setButtonCallback([&](ase::PointerButtonEvent const& e)
            {
                gotButton = e;
            });

    std::string gotText;
    window.setTextCallback([&](ase::TextEvent const& e)
            {
                gotText = e.getText();
            });

    window.injectPointerButtonEvent(0, 1, ase::Vector2f(20.0f, 30.0f),
            ase::ButtonState::down);
    window.injectTextEvent("hi");

    ASSERT_TRUE(gotButton.has_value());
    EXPECT_EQ(1u, gotButton->button);
    EXPECT_EQ(ase::ButtonState::down, gotButton->state);
    EXPECT_EQ(ase::Vector2f(20.0f, 30.0f), gotButton->pos);
    EXPECT_EQ("hi", gotText);
}

TEST(headlessApp, windowCursorDefaultsToArrowAndRoundTrips)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();

    for (bool headless : { false, true })
    {
        auto window = platform.makeWindow(context,
                ase::Vector2i(200, 100),
                headless);

        EXPECT_TRUE(window.getCursor() == ase::Cursor());
        EXPECT_TRUE(window.getCursor().getKind() == ase::CursorKind::arrow);

        window.setCursor(ase::CursorKind::ibeam);
        EXPECT_TRUE(window.getCursor().getKind() == ase::CursorKind::ibeam);

        window.setCursor(ase::CursorKind::hidden);
        EXPECT_TRUE(window.getCursor() == ase::Cursor(
                    ase::CursorKind::hidden));
        EXPECT_TRUE(window.getCursor() != ase::Cursor());
    }
}

TEST(headlessApp, requestFrameDuringAFrameIsNotLost)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);

    int frames = 0;
    window.setFrameCallback([&](ase::Frame const&)
            -> std::optional<std::chrono::microseconds>
            {
                if (++frames == 1)
                    window.requestFrame();
                return std::nullopt;
            });

    loop.post([&](btl::RunLoop::Controller& controller)
            {
                auto token = platform.pause();
                token.step(kFrameStep);
                token.step(kFrameStep);
                token.step(kFrameStep);
                controller.stop();
            });

    platform.run([](ase::Frame const&) { return true; });

    EXPECT_EQ(2, frames);
}

TEST(headlessApp, requestFrameFromAnotherThreadWakesAnIdleLoop)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);

    std::promise<void> idle;
    std::promise<void> finished;

    int frames = 0;
    window.setFrameCallback([&](ase::Frame const&)
            -> std::optional<std::chrono::microseconds>
            {
                // The quiescing frame schedules nothing more; a task posted
                // from it runs once the loop has gone idle.
                if (++frames == 1)
                {
                    loop.post([&](btl::RunLoop::Controller&)
                            {
                                idle.set_value();
                            });
                }
                else
                {
                    stopLoop(loop);
                }
                return std::nullopt;
            });

    std::thread requester([&]
            {
                idle.get_future().wait();
                window.requestFrame();

                if (finished.get_future().wait_for(std::chrono::seconds(10))
                        == std::future_status::timeout)
                {
                    loop.post([](btl::RunLoop::Controller& controller)
                            {
                                controller.stop();
                            });
                }
            });

    platform.run([](ase::Frame const&) { return true; });

    finished.set_value();
    requester.join();

    EXPECT_EQ(2, frames);
}

TEST(headlessApp, requestFrameCutsALongWaitShort)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);

    constexpr std::chrono::milliseconds kRequest{ 300 };

    btl::RunLoop::Timer request;
    std::chrono::steady_clock::time_point firstFrame;
    std::chrono::steady_clock::time_point secondFrame;
    std::chrono::microseconds firstFrameTime{ 0 };
    std::chrono::microseconds secondFrameTime{ 0 };

    int frames = 0;
    window.setFrameCallback([&](ase::Frame const& frame)
            -> std::optional<std::chrono::microseconds>
            {
                if (++frames != 1)
                {
                    secondFrame = std::chrono::steady_clock::now();
                    secondFrameTime = frame.time;
                    stopLoop(loop);
                    return std::nullopt;
                }

                firstFrame = std::chrono::steady_clock::now();
                firstFrameTime = frame.time;
                loop.post([&](btl::RunLoop::Controller& controller)
                        {
                            request = controller.addTimer(kRequest,
                                    [&](btl::RunLoop::Controller&)
                                    {
                                        window.requestFrame();
                                    });
                        });
                return std::chrono::seconds(5);
            });

    platform.run([](ase::Frame const&) { return true; });

    ASSERT_EQ(2, frames);
    EXPECT_LT(std::chrono::duration_cast<std::chrono::milliseconds>(
                secondFrame - firstFrame).count(), 2000);
    EXPECT_GE((secondFrameTime - firstFrameTime).count(),
            (kRequest - kDummyPeriod).count());
}

TEST(headlessApp, aPauseDuringALongWaitIsNotCounted)
{
    constexpr std::chrono::milliseconds kPause{ 400 };
    auto r = pauseDuringAWait(std::chrono::seconds(5),
            std::chrono::milliseconds(100), kPause);

    ASSERT_TRUE(r.advance.has_value());
    EXPECT_LT(r.advance->count(), (r.waitedBeforePause + kPause / 2).count());
}

TEST(headlessApp, aWaitBeforeAShortPauseCounts)
{
    constexpr std::chrono::milliseconds kPause{ 300 };
    auto r = pauseDuringAWait(std::chrono::seconds(5),
            std::chrono::milliseconds(600), kPause);

    ASSERT_TRUE(r.advance.has_value());
    EXPECT_GE(r.advance->count(),
            (r.waitedBeforePause - kDummyPeriod).count());
    EXPECT_EQ(0, r.advance->count() % kDummyPeriod.count());
    EXPECT_LT(r.advance->count(), (r.waitedBeforePause + kPause / 2).count());
}

TEST(headlessApp, aWaitThatEndsDuringAPauseCountsUpToThePause)
{
    constexpr std::chrono::milliseconds kPause{ 1000 };
    auto r = pauseDuringAWait(std::chrono::seconds(1),
            std::chrono::milliseconds(400), kPause);

    ASSERT_TRUE(r.advance.has_value());
    EXPECT_GE(r.advance->count(),
            (r.waitedBeforePause - kDummyPeriod).count());
    EXPECT_EQ(0, r.advance->count() % kDummyPeriod.count());
    EXPECT_LT(r.advance->count(), (r.waitedBeforePause + kPause / 2).count());
}

TEST(headlessApp, aLongWaitEndsOnTime)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);

    constexpr std::chrono::milliseconds kWait{ 600 };

    std::chrono::steady_clock::time_point firstFrame;
    std::chrono::steady_clock::time_point secondFrame;

    int frames = 0;
    window.setFrameCallback([&](ase::Frame const&)
            -> std::optional<std::chrono::microseconds>
            {
                if (++frames != 1)
                {
                    secondFrame = std::chrono::steady_clock::now();
                    stopLoop(loop);
                    return std::nullopt;
                }

                firstFrame = std::chrono::steady_clock::now();
                return kWait;
            });

    platform.run([](ase::Frame const&) { return true; });

    auto waited = std::chrono::duration_cast<std::chrono::microseconds>(
            secondFrame - firstFrame);

    ASSERT_EQ(2, frames);
    EXPECT_GE(waited.count(), std::chrono::microseconds(
                kWait - std::chrono::milliseconds(1)).count());
    EXPECT_LT(waited.count(), 2000000);
}

TEST(headlessApp, eachStepAdvancesTheFrameTimeByItsDt)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);

    std::vector<std::chrono::microseconds> times;

    loop.post([&](btl::RunLoop::Controller& controller)
            {
                auto token = platform.pause();
                token.step(std::chrono::milliseconds(5));
                token.step(std::chrono::milliseconds(7));
                token.step(std::chrono::milliseconds(0));
                token.step(std::chrono::milliseconds(11));
                controller.stop();
            });

    platform.run([&](ase::Frame const& frame)
            {
                times.push_back(frame.time);
                return true;
            });

    std::vector<std::chrono::microseconds> expected{
        std::chrono::milliseconds(5), std::chrono::milliseconds(12),
        std::chrono::milliseconds(12), std::chrono::milliseconds(23) };
    EXPECT_EQ(expected, times);
}

TEST(headlessApp, eachWindowCountsDtFromItsOwnLastFrame)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();

    auto animating = platform.makeWindow(context, ase::Vector2i(200, 100),
            false);
    auto withinAStep = platform.makeWindow(context, ase::Vector2i(200, 100),
            false);
    auto idling = platform.makeWindow(context, ase::Vector2i(200, 100),
            false);

    std::vector<SeenFrame> animatingFrames;
    std::vector<SeenFrame> withinAStepFrames;
    std::vector<SeenFrame> idlingFrames;
    std::vector<SeenFrame> ticks;

    animating.setFrameCallback([&](ase::Frame const& frame)
            -> std::optional<std::chrono::microseconds>
            {
                animatingFrames.push_back(seen(frame));
                return std::chrono::microseconds(0);
            });
    withinAStep.setFrameCallback([&](ase::Frame const& frame)
            -> std::optional<std::chrono::microseconds>
            {
                withinAStepFrames.push_back(seen(frame));
                return kFrameStep;
            });
    idling.setFrameCallback([&](ase::Frame const& frame)
            -> std::optional<std::chrono::microseconds>
            {
                idlingFrames.push_back(seen(frame));
                return std::chrono::milliseconds(30);
            });

    loop.post([&](btl::RunLoop::Controller& controller)
            {
                auto token = platform.pause();
                for (int i = 0; i < 5; ++i)
                    token.step(std::chrono::milliseconds(10));
                controller.stop();
            });

    platform.run([&](ase::Frame const& frame)
            {
                ticks.push_back(seen(frame));
                return true;
            });

    std::vector<SeenFrame> expectedTicks{
        { 10000, 10000, false }, { 20000, 10000, false },
        { 30000, 10000, false }, { 40000, 10000, false },
        { 50000, 10000, false } };
    EXPECT_EQ(expectedTicks, ticks);

    std::vector<SeenFrame> expectedAnimating{
        { 10000, 10000, false }, { 20000, 10000, true },
        { 30000, 10000, true }, { 40000, 10000, true },
        { 50000, 10000, true } };
    EXPECT_EQ(expectedAnimating, animatingFrames);

    std::vector<SeenFrame> expectedWithinAStep{
        { 10000, 10000, false }, { 30000, 20000, true },
        { 50000, 20000, true } };
    EXPECT_EQ(expectedWithinAStep, withinAStepFrames);

    std::vector<SeenFrame> expectedIdling{
        { 10000, 10000, false }, { 40000, 30000, false } };
    EXPECT_EQ(expectedIdling, idlingFrames);
}

TEST(headlessApp, aFrameRequestedInTheFrameBeforeIsContinuous)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);

    std::vector<SeenFrame> frames;
    window.setFrameCallback([&](ase::Frame const& frame)
            -> std::optional<std::chrono::microseconds>
            {
                frames.push_back(seen(frame));
                if (frames.size() < 3)
                    window.requestFrame();
                return std::nullopt;
            });

    loop.post([&](btl::RunLoop::Controller& controller)
            {
                auto token = platform.pause();
                for (int i = 0; i < 4; ++i)
                    token.step(std::chrono::milliseconds(10));
                window.requestFrame();
                token.step(std::chrono::milliseconds(10));
                token.step(std::chrono::milliseconds(10));
                controller.stop();
            });

    platform.run([](ase::Frame const&) { return true; });

    std::vector<SeenFrame> expected{
        { 10000, 10000, false }, { 20000, 10000, true },
        { 30000, 10000, true }, { 50000, 20000, false } };
    EXPECT_EQ(expected, frames);
}

TEST(headlessApp, aDelayedFrameIsNotContinuousEvenWithinALongerStep)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);

    std::vector<SeenFrame> frames;
    window.setFrameCallback([&](ase::Frame const& frame)
            -> std::optional<std::chrono::microseconds>
            {
                frames.push_back(seen(frame));
                return std::chrono::milliseconds(50);
            });

    loop.post([&](btl::RunLoop::Controller& controller)
            {
                auto token = platform.pause();
                for (int i = 0; i < 3; ++i)
                    token.step(std::chrono::milliseconds(100));
                controller.stop();
            });

    platform.run([](ase::Frame const&) { return true; });

    std::vector<SeenFrame> expected{
        { 100000, 100000, false }, { 200000, 100000, false },
        { 300000, 100000, false } };
    EXPECT_EQ(expected, frames);
}

TEST(headlessApp, aNextFrameRequestWithinALongStepIsContinuous)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);

    std::vector<SeenFrame> frames;
    window.setFrameCallback([&](ase::Frame const& frame)
            -> std::optional<std::chrono::microseconds>
            {
                frames.push_back(seen(frame));
                return std::chrono::microseconds(0);
            });

    loop.post([&](btl::RunLoop::Controller& controller)
            {
                auto token = platform.pause();
                for (int i = 0; i < 3; ++i)
                    token.step(std::chrono::milliseconds(100));
                controller.stop();
            });

    platform.run([](ase::Frame const&) { return true; });

    std::vector<SeenFrame> expected{
        { 100000, 100000, false }, { 200000, 100000, true },
        { 300000, 100000, true } };
    EXPECT_EQ(expected, frames);
}

TEST(headlessApp, continuityDoesNotDependOnOtherWindows)
{
    std::vector<bool> expected{ false, false, false };
    EXPECT_EQ(expected, delayedFrameContinuity(false));
    EXPECT_EQ(expected, delayedFrameContinuity(true));
}

TEST(headlessApp, aStallIsFrameTime)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);

    constexpr std::chrono::milliseconds kStall{ 200 };

    std::vector<ase::Frame> frames;
    std::vector<ase::Frame> ticks;
    window.setFrameCallback([&](ase::Frame const& frame)
            -> std::optional<std::chrono::microseconds>
            {
                frames.push_back(frame);
                if (frames.size() == 2)
                    std::this_thread::sleep_for(kStall);
                return std::chrono::microseconds(0);
            });

    platform.run([&](ase::Frame const& frame)
            {
                ticks.push_back(frame);
                return frames.size() < 3;
            });

    ASSERT_EQ(3u, frames.size());
    ASSERT_LE(3u, ticks.size());
    EXPECT_GE(frames[2].dt.count(),
            (kStall - kDummyPeriod).count());
    EXPECT_EQ(0, frames[2].dt.count() % kDummyPeriod.count());
    EXPECT_TRUE(frames[2].continuous);
    EXPECT_EQ(ticks[2].time.count(), frames[2].time.count());
    EXPECT_GE(ticks[2].dt.count(),
            (kStall - kDummyPeriod).count());
}

TEST(headlessApp, frameTimesLieOnTheRefreshGrid)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);

    std::vector<ase::Frame> frames;
    window.setFrameCallback([&](ase::Frame const& frame)
            -> std::optional<std::chrono::microseconds>
            {
                frames.push_back(frame);
                return std::chrono::microseconds(0);
            });

    std::vector<ase::Frame> ticks;
    platform.run([&](ase::Frame const& frame)
            {
                ticks.push_back(frame);
                return ticks.size() < 6;
            });

    ASSERT_EQ(6u, ticks.size());
    for (auto const& tick : ticks)
    {
        EXPECT_GT(tick.dt.count(), 0);
        EXPECT_EQ(0, tick.dt.count() % kDummyPeriod.count());
        EXPECT_EQ(0, tick.time.count() % kDummyPeriod.count());
    }

    ASSERT_EQ(5u, frames.size());
    for (auto const& frame : frames)
        EXPECT_EQ(0, frame.time.count() % kDummyPeriod.count());
}

TEST(headlessApp, aPeriodChangeIsPickedUpOnTheNextTick)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);

    constexpr std::chrono::microseconds kPeriod{ 10000 };

    std::optional<std::chrono::microseconds> changedAt;
    window.setFrameCallback([&](ase::Frame const& frame)
            -> std::optional<std::chrono::microseconds>
            {
                if (!changedAt)
                {
                    changedAt = frame.time;
                    platform.getImpl<ase::DummyPlatform>().setRefreshPeriod(
                            kPeriod);
                }
                return std::chrono::microseconds(0);
            });

    std::vector<ase::Frame> ticks;
    platform.run([&](ase::Frame const& frame)
            {
                ticks.push_back(frame);
                return ticks.size() < 5;
            });

    ASSERT_TRUE(changedAt.has_value());
    EXPECT_EQ(kDummyPeriod.count(), changedAt->count());
    ASSERT_EQ(5u, ticks.size());
    for (std::size_t i = 1; i < ticks.size(); ++i)
    {
        EXPECT_GT(ticks[i].dt.count(), 0);
        EXPECT_EQ(0, ticks[i].dt.count() % kPeriod.count());
        EXPECT_EQ(0, (ticks[i].time - *changedAt).count() % kPeriod.count());
    }
}

TEST(headlessApp, dtIsAWholeNumberOfPeriodsWithAJitteringVblank)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto& dummy = platform.getImpl<ase::DummyPlatform>();
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);

    window.setFrameCallback([](ase::Frame const&)
            -> std::optional<std::chrono::microseconds>
            {
                return std::chrono::microseconds(0);
            });

    constexpr int kJitter[] = { 3, -2, 4, -4, 1, -3 };
    auto origin = std::chrono::steady_clock::now();
    dummy.setVblank(origin);

    std::optional<ase::PauseToken> token;
    btl::RunLoop::Timer resumeTimer;
    bool resumed = false;
    int ticksAfterResume = 0;
    std::vector<std::chrono::microseconds> dts;

    platform.run([&](ase::Frame const& frame)
            {
                dts.push_back(frame.dt);
                dummy.setVblank(origin
                        + std::chrono::microseconds(kJitter[dts.size() % 6]));

                if (resumed)
                    ++ticksAfterResume;

                if (dts.size() == 4)
                {
                    loop.post([&](btl::RunLoop::Controller& controller)
                            {
                                token = platform.pause();
                                resumeTimer = controller.addTimer(
                                        std::chrono::milliseconds(7),
                                        [&](btl::RunLoop::Controller&)
                                        {
                                            resumed = true;
                                            token.reset();
                                        });
                            });
                }

                return dts.size() < 10;
            });

    ASSERT_EQ(10u, dts.size());
    EXPECT_GT(ticksAfterResume, 0);
    for (auto const& dt : dts)
    {
        EXPECT_GT(dt.count(), 0);
        EXPECT_EQ(0, dt.count() % kDummyPeriod.count());
    }
}

TEST(headlessApp, vblankWakesPaceAnAnimation)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto& dummy = platform.getImpl<ase::DummyPlatform>();
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);

    // Each wake must reach the loop before the tick's backstop, two periods
    // after it is due, so the period is long enough to absorb late timers.
    constexpr std::chrono::microseconds kPeriod{ 125000 };
    auto origin = Clock::now();
    dummy.setRefreshPeriod(kPeriod);
    dummy.setVblank(origin);
    dummy.setVblankWakesEnabled(true);

    LoopVblanks vblanks(loop, dummy, origin, kPeriod);

    struct Tick
    {
        std::chrono::microseconds dt;
        Clock::time_point present;
        std::optional<Clock::time_point> wake;
    };

    std::vector<Tick> ticks;
    int frames = 0;
    std::optional<bool> wakesOnWhenIdle;
    window.setFrameCallback([&](ase::Frame const&)
            -> std::optional<std::chrono::microseconds>
            {
                if (++frames < 6)
                    return std::chrono::microseconds(0);

                loop.post([&](btl::RunLoop::Controller& controller)
                        {
                            wakesOnWhenIdle = dummy.areVblankWakesOn();
                            controller.stop();
                        });
                return std::nullopt;
            });

    platform.run([&](ase::Frame const& frame)
            {
                ticks.push_back(Tick{
                        frame.dt,
                        dummy.lastPresentTime(),
                        vblanks.lastWake() });
                return true;
            });

    ASSERT_EQ(6, frames);
    ASSERT_EQ(6u, ticks.size());
    for (std::size_t i = 1; i < ticks.size(); ++i)
    {
        EXPECT_GT(ticks[i].dt.count(), 0);
        EXPECT_EQ(0, ticks[i].dt.count() % kPeriod.count());
        ASSERT_TRUE(ticks[i].wake.has_value());
        EXPECT_EQ(*ticks[i].wake + kPeriod, ticks[i].present);
        EXPECT_GE(ticks[i].present - ticks[i - 1].present, kPeriod);
    }

    ASSERT_TRUE(wakesOnWhenIdle.has_value());
    EXPECT_FALSE(*wakesOnWhenIdle);
}

TEST(headlessApp, aVblankWakeTicksOnlyForAFrameThatReachesItsDueTime)
{
    // When the loop turns its wakes on, a period before the second frame's
    // tick, it gets two at once: 0.4 periods after the vblank of the first
    // frame's present and after the one following it. They snap back to
    // those vblanks, so the first would present a period after the first
    // frame, short of the window's due time. Being stamped rather than
    // timed, they give the same frames however late the loop handles them,
    // as long as it turns them on within a period of when it aimed to.
    constexpr std::chrono::microseconds kPeriod{ 250000 };

    btl::RunLoop loop;
    std::function<void()> deliverWakes;
    ase::Platform platform(std::make_shared<WakeWatchingPlatform>(loop,
                [&deliverWakes]()
                {
                    deliverWakes();
                }));
    auto& dummy = platform.getImpl<WakeWatchingPlatform>();
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);

    dummy.setRefreshPeriod(kPeriod);
    dummy.setVblank(Clock::now());
    dummy.setVblankWakesEnabled(true);

    std::vector<Clock::time_point> wakes;
    deliverWakes = [&]()
    {
        if (!wakes.empty())
            return;

        auto vblank = dummy.lastPresentTime();
        wakes.push_back(vblank + kPeriod * 4 / 10);
        wakes.push_back(vblank + kPeriod * 14 / 10);
        dummy.vblank(wakes[0]);
        loop.post([&](btl::RunLoop::Controller&)
                {
                    dummy.vblank(wakes[1]);
                });
    };

    std::vector<std::chrono::microseconds> frames;
    window.setFrameCallback([&](ase::Frame const& frame)
            -> std::optional<std::chrono::microseconds>
            {
                frames.push_back(frame.time);
                if (frames.size() == 1)
                    return kPeriod * 13 / 10;

                stopLoop(loop);
                return std::nullopt;
            });

    std::vector<std::chrono::microseconds> ticks;
    std::optional<Clock::time_point> present;
    platform.run([&](ase::Frame const& frame)
            {
                ticks.push_back(frame.time);
                present = dummy.lastPresentTime();
                return true;
            });

    ASSERT_EQ(2u, wakes.size());
    ASSERT_EQ(2u, ticks.size());
    ASSERT_EQ(2u, frames.size());
    EXPECT_EQ(2 * kPeriod, frames[1] - frames[0]);
    EXPECT_EQ(wakes[1] - kPeriod * 4 / 10 + kPeriod, *present);
}

TEST(headlessApp, aLateVblankWakeGivesOneFramePerVblank)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto& dummy = platform.getImpl<ase::DummyPlatform>();
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);

    // The first frame presents on the vblank a period after the start. Every
    // wake comes 0.8 periods after a vblank, the first one before that
    // present time, so without snapping it would give a second frame 0.8
    // periods after the first.
    constexpr std::chrono::microseconds kPeriod{ 40000 };
    auto origin = Clock::now();
    dummy.setRefreshPeriod(kPeriod);
    dummy.setVblank(origin);
    dummy.setVblankWakesEnabled(true);

    LoopVblanks vblanks(loop, dummy, origin - kPeriod * 2 / 10, kPeriod);

    int frames = 0;
    window.setFrameCallback([&](ase::Frame const&)
            -> std::optional<std::chrono::microseconds>
            {
                if (++frames < 6)
                    return std::chrono::microseconds(0);

                stopLoop(loop);
                return std::nullopt;
            });

    std::vector<Clock::time_point> presents;
    std::vector<std::chrono::microseconds> dts;
    platform.run([&](ase::Frame const& frame)
            {
                presents.push_back(dummy.lastPresentTime());
                dts.push_back(frame.dt);
                return true;
            });

    ASSERT_EQ(6, frames);
    ASSERT_EQ(6u, presents.size());
    for (std::size_t i = 0; i < presents.size(); ++i)
    {
        EXPECT_EQ(Clock::duration::zero(),
                (presents[i] - origin) % kPeriod);
        if (i != 0)
        {
            EXPECT_GE(presents[i] - presents[i - 1], kPeriod);
            EXPECT_EQ(presents[i] - presents[i - 1], dts[i]);
        }
    }
}

TEST(headlessApp, aTickWaitingForAVblankWakeThatNeverComesStillRuns)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto& dummy = platform.getImpl<ase::DummyPlatform>();
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);

    dummy.setVblankWakesEnabled(true);

    btl::RunLoop::Timer deadline;
    loop.post([&](btl::RunLoop::Controller& controller)
            {
                deadline = controller.addTimer(std::chrono::seconds(10),
                        [](btl::RunLoop::Controller& c)
                        {
                            ADD_FAILURE() << "the test timed out";
                            c.stop();
                        });
            });

    std::vector<ase::Frame> frames;
    bool sawWakes = false;
    window.setFrameCallback([&](ase::Frame const& frame)
            -> std::optional<std::chrono::microseconds>
            {
                frames.push_back(frame);
                sawWakes = sawWakes || dummy.areVblankWakesOn();
                if (frames.size() < 4)
                    return std::chrono::microseconds(0);

                stopLoop(loop);
                return std::nullopt;
            });

    platform.run([](ase::Frame const&) { return true; });

    EXPECT_TRUE(sawWakes);
    ASSERT_EQ(4u, frames.size());
    for (auto const& frame : frames)
        EXPECT_EQ(0, frame.dt.count() % kDummyPeriod.count());
}

TEST(headlessApp, lostVblankWakesFallBackToTheTimer)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto& dummy = platform.getImpl<ase::DummyPlatform>();
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);

    dummy.setVblankWakesEnabled(true);

    int frames = 0;
    window.setFrameCallback([&](ase::Frame const&)
            -> std::optional<std::chrono::microseconds>
            {
                if (++frames < 4)
                    return std::chrono::microseconds(0);

                stopLoop(loop);
                return std::nullopt;
            });

    // No vblank is ever delivered: the loop waits for one until the wakes
    // are lost, then the timer takes over.
    std::atomic<bool> done = false;
    std::atomic<bool> sawWakes = false;
    std::thread loser([&]
            {
                auto deadline = std::chrono::steady_clock::now()
                    + std::chrono::seconds(10);
                while (!dummy.areVblankWakesOn()
                        && std::chrono::steady_clock::now() < deadline)
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }

                sawWakes = dummy.areVblankWakesOn();
                dummy.setVblankWakesEnabled(false);
                window.requestFrame();

                while (!done && std::chrono::steady_clock::now() < deadline)
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));

                if (!done)
                    stopLoop(loop);
            });

    platform.run([](ase::Frame const&) { return true; });

    done = true;
    loser.join();

    EXPECT_TRUE(sawWakes);
    EXPECT_EQ(4, frames);
}

TEST(headlessApp, aSuspendedWindowGetsNoFramesWhileAnotherAnimates)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();

    auto cut = platform.makeWindow(context, ase::Vector2i(200, 100), false);
    auto other = platform.makeWindow(context, ase::Vector2i(200, 100), false);
    auto& cutDummy = cut.getImpl<ase::DummyWindow>();

    std::vector<SeenFrame> cutFrames;
    std::vector<SeenFrame> otherFrames;
    std::vector<SeenFrame> ticks;

    cut.setFrameCallback([&](ase::Frame const& frame)
            -> std::optional<std::chrono::microseconds>
            {
                cutFrames.push_back(seen(frame));
                return std::chrono::microseconds(0);
            });
    other.setFrameCallback([&](ase::Frame const& frame)
            -> std::optional<std::chrono::microseconds>
            {
                otherFrames.push_back(seen(frame));
                return std::chrono::microseconds(0);
            });

    bool suspendedDuringCut = false;
    loop.post([&](btl::RunLoop::Controller& controller)
            {
                auto token = platform.pause();
                token.step(std::chrono::milliseconds(10));
                token.step(std::chrono::milliseconds(10));

                cutDummy.setSuspended(true);
                suspendedDuringCut = cut.isSuspended();
                for (int i = 0; i < 3; ++i)
                    token.step(std::chrono::milliseconds(10));

                cutDummy.setSuspended(false);
                token.step(std::chrono::milliseconds(10));
                token.step(std::chrono::milliseconds(10));
                controller.stop();
            });

    platform.run([&](ase::Frame const& frame)
            {
                ticks.push_back(seen(frame));
                return true;
            });

    EXPECT_TRUE(suspendedDuringCut);
    EXPECT_FALSE(cut.isSuspended());

    std::vector<SeenFrame> expectedTicks{
        { 10000, 10000, false }, { 20000, 10000, false },
        { 30000, 10000, false }, { 40000, 10000, false },
        { 50000, 10000, false }, { 60000, 10000, false },
        { 70000, 10000, false } };
    EXPECT_EQ(expectedTicks, ticks);

    std::vector<SeenFrame> expectedCut{
        { 10000, 10000, false }, { 20000, 10000, true },
        { 60000, 40000, false }, { 70000, 10000, true } };
    EXPECT_EQ(expectedCut, cutFrames);

    std::vector<SeenFrame> expectedOther{
        { 10000, 10000, false }, { 20000, 10000, true },
        { 30000, 10000, true }, { 40000, 10000, true },
        { 50000, 10000, true }, { 60000, 10000, true },
        { 70000, 10000, true } };
    EXPECT_EQ(expectedOther, otherFrames);
}

TEST(headlessApp, aFrameRequestedWhileSuspendedComesOnResume)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);
    auto& dummy = window.getImpl<ase::DummyWindow>();

    std::vector<SeenFrame> frames;
    window.setFrameCallback([&](ase::Frame const& frame)
            -> std::optional<std::chrono::microseconds>
            {
                frames.push_back(seen(frame));
                return std::nullopt;
            });

    loop.post([&](btl::RunLoop::Controller& controller)
            {
                auto token = platform.pause();
                token.step(std::chrono::milliseconds(10));

                dummy.setSuspended(true);
                window.requestFrame();
                token.step(std::chrono::milliseconds(10));
                token.step(std::chrono::milliseconds(10));

                dummy.setSuspended(false);
                token.step(std::chrono::milliseconds(10));
                token.step(std::chrono::milliseconds(10));
                controller.stop();
            });

    platform.run([](ase::Frame const&)
            {
                return true;
            });

    std::vector<SeenFrame> expected{
        { 10000, 10000, false }, { 40000, 30000, false } };
    EXPECT_EQ(expected, frames);
}

TEST(headlessApp, aLoopWithEveryWindowSuspendedIdles)
{
    constexpr std::chrono::milliseconds kSuspendFor{ 100 };

    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);
    auto& dummy = window.getImpl<ase::DummyWindow>();

    std::vector<SeenFrame> frames;
    window.setFrameCallback([&](ase::Frame const& frame)
            -> std::optional<std::chrono::microseconds>
            {
                frames.push_back(seen(frame));
                return std::chrono::microseconds(0);
            });

    btl::RunLoop::Timer deadline;
    btl::RunLoop::Timer resume;
    loop.post([&](btl::RunLoop::Controller& controller)
            {
                deadline = controller.addTimer(std::chrono::seconds(10),
                        [](btl::RunLoop::Controller& c)
                        {
                            ADD_FAILURE() << "the test timed out";
                            c.stop();
                        });
            });

    int ticks = 0;
    int ticksAtSuspend = 0;
    std::optional<int> ticksWhileSuspended;

    platform.run([&](ase::Frame const&)
            {
                ++ticks;
                if (frames.size() == 3
                        && !dummy.isSuspended()
                        && !ticksWhileSuspended)
                {
                    dummy.setSuspended(true);
                    ticksAtSuspend = ticks;
                    loop.post([&](btl::RunLoop::Controller& controller)
                            {
                                resume = controller.addTimer(kSuspendFor,
                                        [&](btl::RunLoop::Controller&)
                                        {
                                            ticksWhileSuspended =
                                                ticks - ticksAtSuspend;
                                            dummy.setSuspended(false);
                                        });
                            });
                }

                return frames.size() < 5;
            });

    ASSERT_TRUE(ticksWhileSuspended);
    EXPECT_LE(*ticksWhileSuspended, 1);

    ASSERT_EQ(5u, frames.size());
    auto resumedDt = std::chrono::microseconds(std::get<1>(frames[3]));
    EXPECT_EQ(std::get<0>(frames[3]) - std::get<0>(frames[2]),
            resumedDt.count());
    EXPECT_GE(resumedDt, kSuspendFor);
    EXPECT_FALSE(std::get<2>(frames[3]));
    EXPECT_TRUE(std::get<2>(frames[4]));
}

TEST(headlessApp, windowReportsSuspendedAsASignal)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);

    App app;
    app.platform(platform);
    app.headless(false);

    auto text = bq::signal::makeInput<std::string>("a");
    auto w = window(bq::signal::constant<std::string>("Test"));
    app.addWindow(w, label(text.signal));

    std::vector<bool> states;
    auto suspended = w.isSuspended();
    auto running = std::move(suspended).map([&states](bool value)
            {
                if (states.empty() || states.back() != value)
                    states.push_back(value);
                return true;
            });

    std::uint64_t framesBefore = 0;
    std::uint64_t framesWhileSuspended = 0;
    std::uint64_t framesAfter = 0;
    std::vector<bool> statesWhileSuspended;

    loop.post([&](btl::RunLoop::Controller& controller)
            {
                auto token = platform.pause();
                framesBefore = stepUntilNoFrame(app, token);

                test::WindowInput::setSuspended(app, 0, true);
                text.handle.set("b");
                for (int i = 0; i < 10; ++i)
                    token.step(kFrameStep);

                framesWhileSuspended = test::FrameDriver::windowFrames(app, 0);
                statesWhileSuspended = states;

                test::WindowInput::setSuspended(app, 0, false);
                for (int i = 0; i < 10; ++i)
                    token.step(kFrameStep);

                framesAfter = test::FrameDriver::windowFrames(app, 0);
                controller.stop();
            });

    app.run(std::move(running));

    EXPECT_EQ((std::vector<bool>{ false, true }), statesWhileSuspended);
    EXPECT_EQ((std::vector<bool>{ false, true, false }), states);
    EXPECT_EQ(framesBefore, framesWhileSuspended);
    EXPECT_EQ(framesWhileSuspended + 1, framesAfter);
}

TEST(headlessApp, windowTearingIsOffByDefaultAndRoundTrips)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();

    for (bool headless : { false, true })
    {
        auto window = platform.makeWindow(context,
                ase::Vector2i(200, 100),
                headless);

        EXPECT_FALSE(window.isTearingAllowed());

        window.setTearingAllowed(true);
        EXPECT_TRUE(window.isTearingAllowed());

        window.setTearingAllowed(false);
        EXPECT_FALSE(window.isTearingAllowed());
    }
}

TEST(headlessApp, runPauseStepResumeKeepsOneTimeline)
{
    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();
    auto window = platform.makeWindow(context, ase::Vector2i(200, 100), false);

    enum class Phase { running, paused, resumed };

    struct Record
    {
        Phase phase;
        std::chrono::microseconds time;
        std::chrono::microseconds dt;
        std::chrono::steady_clock::time_point wall;
    };

    Phase phase = Phase::running;
    std::vector<Record> records;
    std::optional<ase::PauseToken> token;
    btl::RunLoop::Timer resumeTimer;
    std::chrono::steady_clock::time_point resumedAt;
    int framesDrawnAfterResume = 0;

    window.setFrameCallback([&](ase::Frame const&)
            -> std::optional<std::chrono::microseconds>
            {
                if (phase == Phase::resumed)
                    ++framesDrawnAfterResume;
                return std::chrono::microseconds(0);
            });

    auto pauseAndStep = [&](btl::RunLoop::Controller& controller)
    {
        token = platform.pause();
        phase = Phase::paused;
        token->step(std::chrono::milliseconds(5));
        token->step(std::chrono::milliseconds(7));

        resumeTimer = controller.addTimer(std::chrono::milliseconds(30),
                [&](btl::RunLoop::Controller&)
                {
                    phase = Phase::resumed;
                    resumedAt = std::chrono::steady_clock::now();
                    token.reset();
                });
    };

    int ticks = 0;
    platform.run([&](ase::Frame const& frame)
            {
                records.push_back({ phase, frame.time, frame.dt,
                        std::chrono::steady_clock::now() });

                if (phase == Phase::running && ++ticks == 3)
                    loop.post(pauseAndStep);

                if (phase == Phase::resumed && ++ticks == 6)
                    return false;

                return true;
            });

    ASSERT_GE(records.size(), 7u);

    std::chrono::microseconds previous{ 0 };
    for (auto const& record : records)
    {
        EXPECT_EQ((previous + record.dt).count(), record.time.count());
        previous = record.time;
    }

    std::vector<std::chrono::microseconds> steps;
    for (auto const& record : records)
    {
        if (record.phase == Phase::paused)
            steps.push_back(record.dt);
    }
    std::vector<std::chrono::microseconds> expectedSteps{
        std::chrono::milliseconds(5), std::chrono::milliseconds(7) };
    EXPECT_EQ(expectedSteps, steps);

    for (auto const& record : records)
    {
        if (record.phase != Phase::paused)
            EXPECT_EQ(0, record.dt.count() % kDummyPeriod.count());
    }

    auto firstResumed = std::find_if(records.begin(), records.end(),
            [](Record const& record)
            {
                return record.phase == Phase::resumed;
            });
    ASSERT_NE(records.end(), firstResumed);
    auto sinceResume = std::chrono::duration_cast<std::chrono::microseconds>(
            firstResumed->wall - resumedAt);
    EXPECT_LE(firstResumed->dt.count(),
            (sinceResume + kDummyPeriod).count());
    EXPECT_EQ(0, firstResumed->dt.count() % kDummyPeriod.count());

    EXPECT_GT(framesDrawnAfterResume, 0);
}

TEST(headlessApp, secondAppRunsInTheSameProcess)
{
    // App::run clones its windows rather than consuming them, so a second app
    // can build and run in the same process without hitting an emptied widget.
    for (int i = 0; i < 2; ++i)
    {
        btl::RunLoop loop;

        App app;
        app.platform(ase::makeDummyPlatform(loop));
        app.addWindow(
                window(bq::signal::constant<std::string>("Test")),
                label("Rerun"));

        int result = test::FrameDriver::run(app, loop, 3, kFrameStep);

        EXPECT_EQ(0, result);
    }
}

TEST(headlessApp, withAnimationIsANoOpWithNoRunningApp)
{
    // The free withAnimation reaches the singleton app; with no run active its
    // window impls are empty, so it must be a harmless no-op, not a crash.
    withAnimation(std::chrono::milliseconds(100), avg::curve::linear,
            [] {});

    SUCCEED();
}

TEST(headlessApp, oneChangeDrawsOneFrame)
{
    auto text = bq::signal::makeInput<std::string>("a");

    std::uint64_t idleFrames = 0;
    std::uint64_t frames = 0;

    runScript(label(text.signal), [&](App& app, ase::PauseToken& token)
            {
                idleFrames = stepUntilNoFrame(app, token);

                text.handle.set("b");
                for (int i = 0; i < 10; ++i)
                    token.step(kFrameStep);

                frames = test::FrameDriver::windowFrames(app, 0);
            });

    EXPECT_EQ(idleFrames + 1, frames);
}

TEST(headlessApp, changeInsideWithAnimationIsDrawn)
{
    auto text = bq::signal::makeInput<std::string>("a");

    std::uint64_t idleFrames = 0;
    std::uint64_t frames = 0;
    std::uint64_t settledFrames = 0;

    runScript(label(text.signal), [&](App& app, ase::PauseToken& token)
            {
                idleFrames = stepUntilNoFrame(app, token);

                {
                    auto guard = app.withAnimation(avg::AnimationOptions{
                            std::chrono::milliseconds(100),
                            avg::curve::linear });
                    text.handle.set("b");
                }

                frames = stepUntilNoFrame(app, token);

                for (int i = 0; i < 10; ++i)
                    token.step(kFrameStep);

                settledFrames = test::FrameDriver::windowFrames(app, 0);
            });

    EXPECT_LT(idleFrames, frames);
    EXPECT_EQ(frames, settledFrames);
}

namespace
{
    std::pair<bool, bool> removeRow(std::chrono::milliseconds duration)
    {
        bq::signal::Collection<std::string> items;
        {
            auto transaction = items.write();
            transaction.pushBack("stays");
            transaction.pushBack("leaves");
        }

        auto rows = bq::signal::forEach(items,
                [](bq::signal::AnySignal<std::string> text, std::uint64_t)
                    -> AnyWidget
                {
                    return label(std::move(text))
                        | modifier::transition(modifier::transitionLeft());
                });

        bool shownBefore = false;
        bool shownAfter = true;
        float x = 0.0f;
        float y = 0.0f;

        runScript(vbox(std::move(rows)),
                [&](App& app, ase::PauseToken& token)
                {
                    stepUntilNoFrame(app, token);
                    shownBefore = test::WindowInput::findText(app, 0,
                            "leaves", x, y);

                    {
                        auto guard = app.withAnimation(avg::AnimationOptions{
                                duration,
                                avg::curve::linear });
                        auto transaction = items.write();
                        transaction.erase(transaction.items().begin() + 1);
                    }

                    stepUntilNoFrame(app, token);
                    shownAfter = test::WindowInput::findText(app, 0,
                            "leaves", x, y);
                });

        return { shownBefore, shownAfter };
    }
} // namespace

TEST(headlessApp, anUpdateAfterAnimationOnlyFramesCountsFromTheLastUpdate)
{
    bq::signal::Collection<std::string> items;
    {
        auto transaction = items.write();
        transaction.pushBack("stays");
        transaction.pushBack("leaves");
    }

    auto rows = bq::signal::forEach(items,
            [](bq::signal::AnySignal<std::string> text, std::uint64_t)
                -> AnyWidget
            {
                return label(std::move(text))
                    | modifier::transition(modifier::transitionLeft());
            });

    auto updates = std::make_shared<std::vector<SeenUpdate>>();

    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);

    App app;
    app.platform(platform);
    app.addWindow(window(bq::signal::wrap(UpdateRecorder(updates))),
            vbox(std::move(rows)));

    std::size_t updatesBefore = 0;
    std::size_t updatesDuring = 0;
    std::uint64_t framesBefore = 0;
    std::uint64_t framesAfter = 0;

    loop.post([&](btl::RunLoop::Controller& controller)
            {
                auto token = platform.pause();
                stepUntilNoFrame(app, token);

                {
                    auto guard = app.withAnimation(avg::AnimationOptions{
                            std::chrono::milliseconds(100),
                            avg::curve::linear });
                    auto transaction = items.write();
                    transaction.erase(transaction.items().begin() + 1);
                }

                token.step(kFrameStep);
                updatesBefore = updates->size();
                framesBefore = test::FrameDriver::windowFrames(app, 0);

                for (int i = 0; i < 3; ++i)
                    token.step(kFrameStep);
                updatesDuring = updates->size();

                items.write().pushBack("arrives");
                token.step(kFrameStep);
                framesAfter = test::FrameDriver::windowFrames(app, 0);
                controller.stop();
            });

    app.run();

    ASSERT_EQ(updatesBefore, updatesDuring);
    ASSERT_EQ(updatesBefore + 1, updates->size());
    ASSERT_EQ(framesBefore + 4, framesAfter);
    SeenUpdate expected{ 4 * kFrameStep.count(), false };
    EXPECT_EQ(expected, updates->back());
}

TEST(headlessApp, leavingNodeIsRemovedWhenItsTransitionEnds)
{
    auto [shownBefore, shownAfter] = removeRow(std::chrono::milliseconds(100));

    EXPECT_TRUE(shownBefore);
    EXPECT_FALSE(shownAfter);
}

TEST(headlessApp, leavingNodeWithAZeroDurationIsRemoved)
{
    auto [shownBefore, shownAfter] = removeRow(std::chrono::milliseconds(0));

    EXPECT_TRUE(shownBefore);
    EXPECT_FALSE(shownAfter);
}

TEST(headlessApp, aWakeFiredAfterTheWindowIsGoneIsHarmless)
{
    auto text = bq::signal::makeInput<std::string>("a");

    // Observes the input before the window does, so a set reaches this
    // callback first and holds the window's wake until the window is gone.
    auto blocker = bq::signal::makeSignalContext(text.signal);
    std::promise<void> entered;
    std::promise<void> release;
    auto released = release.get_future().share();
    std::atomic<bool> blocking{ false };
    blocker.observe([&, released]
            {
                if (blocking.exchange(false))
                {
                    entered.set_value();
                    released.wait();
                }
            });

    btl::RunLoop loop;
    auto platform = ase::makeDummyPlatform(loop);

    App app;
    app.platform(platform);
    Window observing = window(bq::signal::constant<std::string>("Observing"));
    app.addWindow(observing, label(text.signal));
    app.addWindow(window(bq::signal::constant<std::string>("Other")),
            label("Other"));

    std::size_t windowsAfterRemove = 0;

    loop.post([&](btl::RunLoop::Controller& controller)
            {
                auto token = platform.pause();
                for (int i = 0; i < 3; ++i)
                    token.step(kFrameStep);

                blocking = true;
                std::thread setter([&]
                        {
                            text.handle.set("b");
                        });
                if (entered.get_future().wait_for(std::chrono::seconds(10))
                        == std::future_status::timeout)
                {
                    ADD_FAILURE() << "the set never reached the blocker";
                    release.set_value();
                    setter.join();
                    controller.stop();
                    return;
                }

                app.removeWindow(observing.getId());
                for (int i = 0; i < 3; ++i)
                    token.step(kFrameStep);
                windowsAfterRemove = test::WindowInput::count(app);

                release.set_value();
                setter.join();

                controller.stop();
            });

    app.run();

    EXPECT_EQ(1u, windowsAfterRemove);
}
