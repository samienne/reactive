#include "platformbase.h"

#include "windowbase.h"
#include "window.h"

#include <btl/runloop.h>

#include <tracy/Tracy.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <optional>

namespace ase
{

namespace
{
    using Clock = std::chrono::steady_clock;

    constexpr std::chrono::microseconds kFenceRecheckInterval{ 1000 };

    // The first point of the grid of `period` through `origin` after `t`.
    Clock::time_point gridPointAfter(Clock::time_point t,
            Clock::time_point origin,
            std::chrono::microseconds period)
    {
        auto offset = t - origin;
        auto n = offset / period;
        if (offset < offset.zero() && n * period != offset)
            --n;

        return origin + (n + 1) * period;
    }
} // namespace

PlatformBase::PlatformBase(btl::RunLoop& loop) :
    loop_(loop)
{
}

void PlatformBase::run(std::function<bool(Frame const&)> frameCallback)
{
    Clock clock;
    lastPresent_ = clock.now();
    pausedAt_ = lastPresent_;

    std::chrono::microseconds frameTime{ 0 };
    std::chrono::microseconds period = currentTiming().period;

    // The pending tick is a post, a timer, or a vblank wake. Its wall-clock
    // aim is unset while it is a post.
    bool tickScheduled = false;
    bool tickOnVblank = false;
    btl::RunLoop::Timer tickTimer;
    std::optional<Clock::time_point> tickTimerDue;

    std::function<void(btl::RunLoop::Controller&)> tick;
    std::function<void(btl::RunLoop::Controller&)> tickOnNextVblank;

    // The backend delivers vblanks only while a tick waits for one.
    auto syncVblankWakes = [this, &tickScheduled, &tickOnVblank]()
    {
        bool wanted = tickScheduled && tickOnVblank;
        if (wanted != vblankWakesOn_)
        {
            vblankWakesOn_ = wanted;
            setVblankWakes(wanted);
        }
    };

    auto clearTick = [&tickScheduled, &tickOnVblank, &tickTimer,
            &tickTimerDue]()
    {
        tickScheduled = false;
        tickOnVblank = false;
        tickTimer.detach();
        tickTimerDue = std::nullopt;
    };

    // With vblank wakes, a tick within a period waits for the next wake and a
    // later one first sleeps on a timer until a period before it.
    auto armTick = [this, &tickScheduled, &tickOnVblank, &tickTimer,
            &tickTimerDue, &tick, &tickOnNextVblank, &clock, &period,
            &syncVblankWakes](
            btl::RunLoop::Controller& controller, Clock::time_point at)
    {
        tickScheduled = true;
        tickOnVblank = false;
        tickTimer = btl::RunLoop::Timer();
        tickTimerDue = std::nullopt;

        auto now = clock.now();
        if (at <= now)
        {
            controller.post(tick);
        }
        else if (!hasVblankWakes())
        {
            tickTimer = controller.addTimer(
                    std::chrono::ceil<std::chrono::microseconds>(at - now),
                    tick);
            tickTimerDue = at;
        }
        else if (at - now <= period)
        {
            tickOnVblank = true;
            tickTimerDue = at;
        }
        else
        {
            tickTimer = controller.addTimer(
                    std::chrono::ceil<std::chrono::microseconds>(
                        at - period - now),
                    tickOnNextVblank);
            tickTimerDue = at;
        }

        syncVblankWakes();
    };

    tickOnNextVblank = [&tickTimer, &tickTimerDue, &armTick](
            btl::RunLoop::Controller& controller)
    {
        tickTimer.detach();
        armTick(controller, *tickTimerDue);
    };

    // Nothing wakes the loop when a fence signals, so while a window is held
    // back by its fences a timer polls them and wakes the loop, as a
    // requestFrame() would, once one of those windows gets a slot back.
    std::size_t heldBack = 0;
    btl::RunLoop::Timer fenceTimer;
    bool fenceTimerArmed = false;
    std::function<void(btl::RunLoop::Controller&)> recheckFences;

    auto armFenceRecheck = [this, &heldBack, &fenceTimer, &fenceTimerArmed,
            &recheckFences](btl::RunLoop::Controller& controller)
    {
        if (heldBack == 0 || fenceTimerArmed)
            return;

        fenceTimerArmed = true;
        fenceTimer = controller.addTimer(kFenceRecheckInterval,
                recheckFences);
    };

    // A wake cuts a pending timer short, but never to sooner than the
    // earliest tick that can present after the last frame. A tick waiting
    // for a vblank is at most a period away; it moves to the timer when the
    // backend has lost its vblank wakes.
    auto wakeTick = [this, &tickScheduled, &tickOnVblank, &tickTimerDue,
            &clock, &armTick](btl::RunLoop::Controller& controller)
    {
        if (tickScheduled && tickOnVblank)
        {
            if (!hasVblankWakes())
                armTick(controller, tickTimerDue.value_or(lastPresent_));

            return;
        }

        if (tickScheduled && !tickTimerDue)
            return;

        if (tickScheduled
                && *tickTimerDue <= std::max(clock.now(), lastPresent_))
        {
            return;
        }

        armTick(controller, lastPresent_);
    };

    // Between ticks the count only grows through a requestFrame(), which
    // wakes the loop itself, so a lower count means a window got a slot back.
    // A fence can signal between any two counts, so each recheck counts once
    // and keeps that count as the next baseline.
    recheckFences = [this, &heldBack, &fenceTimer, &fenceTimerArmed,
            &armFenceRecheck, &wakeTick](btl::RunLoop::Controller& controller)
    {
        fenceTimerArmed = false;
        fenceTimer.detach();

        auto count = countHeldBackWindows();
        if (count < heldBack)
            wakeTick(controller);

        heldBack = count;
        armFenceRecheck(controller);
    };

    auto scheduleTick = [this, &tickScheduled, &tickOnVblank, &tickTimerDue,
            &frameTime, &heldBack, &armFenceRecheck, &armTick,
            &syncVblankWakes](btl::RunLoop::Controller& controller,
            DisplayTiming const& timing)
    {
        // A window whose fence signals after this count is a drop the recheck
        // sees; one that signalled before it is renderable again and sets the
        // earliest frame time below.
        heldBack = countHeldBackWindows();
        armFenceRecheck(controller);

        if (tickScheduled)
            return;

        // Wake for the first present time at or after the earliest window
        // that can render is next due. A saturated or quiesced window
        // schedules nothing -- the fence recheck or a requestFrame() brings it
        // back -- except that vblank wakes keep running for a saturated one,
        // and the next wake that finds it renderable ticks.
        auto earliest = earliestFrameTime(timing.period);
        if (!earliest)
        {
            if (heldBack != 0 && hasVblankWakes())
            {
                tickScheduled = true;
                tickOnVblank = true;
                tickTimerDue = std::nullopt;
                syncVblankWakes();
            }

            return;
        }

        auto due = lastPresent_ + (std::max(*earliest, frameTime) - frameTime);
        armTick(controller, tickTimeFor(due, timing));
    };

    // The one frame body: ticks and steps both advance the same frameTime.
    auto produceFrame = [this, &frameCallback, &frameTime](
            std::chrono::microseconds dt, std::chrono::microseconds period)
    {
        frameTime += dt;

        Frame frame{ frameTime, dt };

        bool keepRunning;
        {
            ZoneScopedN("frameCallback");
            keepRunning = frameCallback(frame);
        }

        if (keepRunning)
            renderDirtyWindows(frame, period);

        return keepRunning;
    };

    // A tick presenting at `present`, then the next one scheduled.
    auto produceTick = [this, &period, &produceFrame, &scheduleTick,
            &syncVblankWakes](btl::RunLoop::Controller& controller,
            DisplayTiming const& timing, Clock::time_point present)
    {
        ZoneScopedN("frameTick");

        period = timing.period;

        // The present time stays on the measured grid, but `dt` is a whole
        // number of periods even when the vblank jitters or a resume shifted
        // the last present time off the grid.
        auto periods = (present - lastPresent_ + timing.period / 2)
            / timing.period;
        auto dt = std::max<Clock::rep>(periods, 1) * timing.period;
        lastPresent_ = present;

        if (!produceFrame(dt, timing.period))
        {
            syncVblankWakes();
            controller.stop();
            return;
        }

        // Reschedule to the earliest window's next-frame time; a saturated
        // window instead resumes on the fence recheck, so the loop is never
        // blocked on backpressure.
        scheduleTick(controller, timing);
        syncVblankWakes();
    };

    tick = [this, &tickTimerDue, &clock, &clearTick, &syncVblankWakes,
            &produceTick](btl::RunLoop::Controller& controller)
    {
        auto aimedAt = tickTimerDue;
        clearTick();

        if (pauseCount_ != 0)
        {
            syncVblankWakes();
            return;
        }

        auto timing = currentTiming();

        // A timer aimed one period before a present time counts as on time
        // up to half a period either side, which absorbs timer slack and
        // vblank jitter.
        auto now = clock.now();
        if (aimedAt)
            now = std::max(now, *aimedAt + timing.period / 2);

        produceTick(controller, timing, presentTime(now, timing));
    };

    // A wake's frame presents a period after it, so a wake ticks once that
    // present time reaches the earliest due window, up to half a period
    // early. A wake handled late counts from half a period ago.
    onVblank_ = [this, &tickScheduled, &tickOnVblank, &frameTime, &heldBack,
            &clock, &clearTick, &syncVblankWakes, &produceTick](
            btl::RunLoop::Controller& controller, Clock::time_point wake)
    {
        if (!tickScheduled || !tickOnVblank)
            return;

        if (pauseCount_ != 0)
        {
            clearTick();
            syncVblankWakes();
            return;
        }

        auto timing = currentTiming();
        timing.vblank = wake;

        auto earliest = earliestFrameTime(timing.period);
        if (!earliest)
        {
            if (heldBack == 0)
            {
                clearTick();
                syncVblankWakes();
            }

            return;
        }

        auto now = clock.now();
        auto present = presentTime(std::max(wake, now - timing.period / 2),
                timing);
        auto due = lastPresent_ + (std::max(*earliest, frameTime) - frameTime);
        if (present + timing.period / 2 < due)
            return;

        clearTick();
        produceTick(controller, timing, present);
    };

    scheduleTick_ = [&wakeTick](btl::RunLoop::Controller& c)
        {
            wakeTick(c);
        };

    // A step replaces the real time the paused clock was owed, so the
    // first tick after the resume counts only from the resume.
    stepFrame_ = [this, &clock, &produceFrame](
            std::chrono::microseconds dt) -> bool
    {
        lastPresent_ = clock.now();
        pausedAt_ = lastPresent_;

        return produceFrame(dt, currentTiming().period);
    };

    btl::RunLoop::Source wakeSourceRegistration;

    loop_.post([this, &wakeSourceRegistration, &wakeTick](
            btl::RunLoop::Controller& controller)
        {
            btl::NativeHandle handle = wakeSource();
            if (handle.valid())
            {
                wakeSourceRegistration = controller.addReadable(handle,
                        [this, &wakeTick](btl::RunLoop::Controller& c)
                        {
                            handleEvents();
                            wakeTick(c);
                        });
            }

            wakeTick(controller);
        });

    loop_.run();

    if (vblankWakesOn_)
    {
        vblankWakesOn_ = false;
        setVblankWakes(false);
    }

    scheduleTick_ = nullptr;
    stepFrame_ = nullptr;
    onVblank_ = nullptr;
}

void PlatformBase::renderDirtyWindows(Frame const& frame,
        std::chrono::microseconds period)
{
    ZoneScopedN("renderDirtyWindows");

    auto& renderWindows = getRenderWindows();

    for (auto& weakWindow : renderWindows)
    {
        if (auto window = weakWindow.lock())
        {
            // Render a window that is due and has a free in-flight slot; a
            // saturated one is skipped without blocking, and the fence recheck
            // wakes the loop to retry it.
            auto due = window->nextFrameTime();
            if (due && *due <= frame.time && window->canAcquire())
            {
                window->frame(windowFrame(*window, frame, period));
                window->submitFrameFence();
            }
        }
    }

    FrameMark;
}

std::optional<std::chrono::microseconds>
PlatformBase::earliestFrameTime(std::chrono::microseconds period)
{
    std::optional<std::chrono::microseconds> earliest;

    for (auto& weakWindow : getRenderWindows())
    {
        if (auto window = weakWindow.lock())
        {
            // Only a window that can render now sets the cadence; a saturated
            // one waits for the fence recheck, not a timer.
            if (window->canAcquire())
            {
                auto due = window->nextFrameTime();
                if (due)
                {
                    // A live animation asks to render ASAP (onFrame returns 0);
                    // the platform, not the content, owns the pace, so hold the
                    // next frame to at least a period after the last one rather
                    // than free-running the loop. A longer requested delay
                    // (an idle window) is left alone.
                    auto last = window->lastFrameTime();
                    if (last && *last + period > *due)
                        due = *last + period;

                    if (!earliest || *due < *earliest)
                        earliest = due;
                }
            }
        }
    }

    return earliest;
}

Frame PlatformBase::windowFrame(WindowBase const& window,
        Frame const& tick,
        std::chrono::microseconds period) const
{
    auto last = window.lastFrameTime();
    if (!last)
        return Frame{ tick.time, tick.dt };

    // However late the frame comes, asking for the next one is enough.
    auto asked = window.askedFrameTime();
    bool continuous = asked && *asked <= *last + period;

    return Frame{ tick.time, tick.time - *last, continuous };
}

std::size_t PlatformBase::countHeldBackWindows()
{
    std::size_t count = 0;

    for (auto& weakWindow : getRenderWindows())
    {
        auto window = weakWindow.lock();
        if (window && window->nextFrameTime() && !window->canAcquire())
            ++count;
    }

    return count;
}

void PlatformBase::pauseFrames()
{
    auto const now = Clock::now();

    if (pauseCount_++ == 0)
        pausedAt_ = now;
}

void PlatformBase::resumeFrames()
{
    if (pauseCount_ == 0)
        return;

    if (--pauseCount_ != 0)
        return;

    // The paused interval is not frame time: shift the clock past it.
    lastPresent_ += Clock::now() - pausedAt_;

    requestFrame();
}

bool PlatformBase::stepFrame(std::chrono::microseconds dt)
{
    return stepFrame_ ? stepFrame_(dt) : false;
}

void PlatformBase::requestFrame()
{
    if (!wakePosted_.exchange(true))
    {
        loop_.post([this](btl::RunLoop::Controller& controller)
            {
                wakePosted_ = false;
                if (scheduleTick_)
                    scheduleTick_(controller);
            });
    }
}

btl::RunLoop& PlatformBase::runLoop()
{
    return loop_;
}

PlatformBase::DisplayTiming PlatformBase::displayTiming()
{
    return DisplayTiming{};
}

PlatformBase::DisplayTiming PlatformBase::currentTiming()
{
    auto timing = displayTiming();
    if (timing.period <= timing.period.zero())
        timing.period = DisplayTiming{}.period;

    return timing;
}

PlatformBase::Clock::time_point PlatformBase::presentTime(Clock::time_point t,
        DisplayTiming const& timing) const
{
    auto origin = timing.vblank.value_or(lastPresent_);
    auto next = gridPointAfter(lastPresent_ + timing.period / 2,
            origin,
            timing.period);

    return std::max(next, gridPointAfter(t, origin, timing.period));
}

PlatformBase::Clock::time_point PlatformBase::tickTimeFor(Clock::time_point due,
        DisplayTiming const& timing) const
{
    auto origin = timing.vblank.value_or(lastPresent_);
    auto atOrAfterDue = gridPointAfter(due - Clock::duration(1),
            origin,
            timing.period);

    return presentTime(atOrAfterDue - Clock::duration(1), timing)
        - timing.period;
}

btl::NativeHandle PlatformBase::wakeSource()
{
    return {};
}

bool PlatformBase::hasVblankWakes()
{
    return false;
}

void PlatformBase::setVblankWakes(bool)
{
}

void PlatformBase::deliverVblank(Clock::time_point time)
{
    vblankTime_ = time.time_since_epoch().count();

    if (!vblankPosted_.exchange(true))
    {
        loop_.post([this](btl::RunLoop::Controller& controller)
            {
                vblankPosted_ = false;
                if (onVblank_)
                {
                    onVblank_(controller,
                            Clock::time_point(Clock::duration(vblankTime_)));
                }
            });
    }
}

} // namespace ase
