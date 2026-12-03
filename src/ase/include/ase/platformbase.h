#pragma once

#include "platformimpl.h"

#include <btl/nativehandle.h>
#include <btl/runloop.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace ase
{
    class WindowBase;
    struct Frame;

    /**
     * @brief The shared base every backend platform derives from.
     *
     * Owns the single frame-loop implementation -- `run()`, the pause/step
     * control, and `requestFrame()` over the injected run loop -- and leaves
     * each backend only its per-tick hooks: event draining, display timing,
     * wake source, and the live render-window list.
     */
    class ASE_EXPORT PlatformBase : public PlatformImpl
    {
    public:
        void run(std::function<bool(Frame const&)> frameCallback) override;
        void pauseFrames() override;
        void resumeFrames() override;
        bool stepFrame(std::chrono::microseconds dt) override;
        void requestFrame() override;
        btl::RunLoop& runLoop() override;

    protected:
        using Clock = std::chrono::steady_clock;

        /**
         * @brief The display timing a tick's frame is paced to.
         *
         * Frame times lie on the grid of `period` through `vblank`, or through
         * the last frame's time when no vblank is known.
         */
        struct DisplayTiming
        {
            std::chrono::microseconds period{ 16667 };
            std::optional<Clock::time_point> vblank;
        };

        /** @brief Bind the platform to the run loop it drives frames on.
         *
         * The loop is owned by the caller (App, a test) and must outlive the
         * platform, which holds it only by reference.
         */
        explicit PlatformBase(btl::RunLoop& loop);

        /** @brief Drain the backend's OS event source, firing the window
         * handlers.
         *
         * Called by the loop when its `wakeSource()` signals input; a headless
         * backend with no OS source leaves this a no-op.
         */
        virtual void handleEvents() = 0;

        /**
         * @brief The refresh period and, where known, a recent vblank.
         *
         * The default is a 16667 us period with no vblank.
         */
        virtual DisplayTiming displayTiming();

        /**
         * @brief Whether vblank wakes can pace the loop now.
         *
         * False by default. Queried on the loop thread whenever a tick is
         * scheduled. A backend that loses its wakes starts returning false
         * and calls `requestFrame()`, so a tick waiting for a wake moves to
         * the timer.
         */
        virtual bool hasVblankWakes();

        /**
         * @brief Start or stop the vblank wakes.
         *
         * Called on the loop thread when the wanted state changes. While they
         * are on, the backend calls `deliverVblank()` for every vblank.
         */
        virtual void setVblankWakes(bool on);

        /**
         * @brief Wake the loop for a vblank at `time`.
         *
         * Safe from any thread. A vblank delivered while an earlier one is
         * still pending replaces it, and one not later than the last handled
         * is ignored.
         */
        void deliverVblank(Clock::time_point time);

        /**
         * @brief The intended present time of the last frame.
         *
         * Loop thread only.
         */
        Clock::time_point lastPresentTime() const;

        /** @brief The OS handle the loop waits on for input, drained via
         * `handleEvents()`.
         *
         * Invalid by default -- a headless backend with no OS event source.
         * Called once, at loop start.
         */
        virtual btl::NativeHandle wakeSource();

        /** @brief The backend's live list of windows the loop renders each dirty
         * tick.
         *
         * Re-read every tick and never snapshotted, since windows open and close
         * during a run.
         */
        virtual std::vector<std::weak_ptr<WindowBase>>& getRenderWindows() = 0;

        btl::RunLoop& loop_;

        // Set (possibly off-thread) by requestFrame() to coalesce a burst of
        // wake requests into a single posted task.
        std::atomic<bool> wakePosted_ = false;

        // Installed while run() is active, cleared when it returns, so
        // requestFrame() and a pause token can reach the loop-local tick.
        std::function<void(btl::RunLoop::Controller&)> scheduleTick_;
        std::function<bool(std::chrono::microseconds)> stepFrame_;

        // Depth of outstanding pause tokens; non-zero suspends auto-cadence
        // frames.
        int pauseCount_ = 0;

    private:
        // displayTiming() with a period that is not positive replaced by the
        // default.
        DisplayTiming currentTiming();

        void renderDirtyWindows(Frame const& frame,
                std::chrono::microseconds period);

        // The tick's frame as `window` sees it: `dt` from its own last frame.
        Frame windowFrame(WindowBase const& window,
                Frame const& tick,
                std::chrono::microseconds period) const;

        // The earliest frame time a renderable window wants its next frame at,
        // or nullopt if none does; the loop schedules its next tick to this.
        std::optional<std::chrono::microseconds> earliestFrameTime(
                std::chrono::microseconds period);

        // The intended present time of a tick at `t`: the first grid point
        // after `t` and after the last frame's.
        Clock::time_point presentTime(Clock::time_point t,
                DisplayTiming const& timing) const;

        // The whole number of periods, at least one, from the last present
        // time to `present`, so `dt` stays on the grid when the vblank
        // jitters or a resume shifted the last present time off it.
        std::chrono::microseconds dtUntil(Clock::time_point present,
                std::chrono::microseconds period) const;

        // When to tick for a present time at or after `due`: one period
        // before it.
        Clock::time_point tickTimeFor(Clock::time_point due,
                DisplayTiming const& timing) const;

        // How many windows want a frame but have no free in-flight slot.
        std::size_t countHeldBackWindows();

        // The last frame's intended present time on the wall clock, shifted
        // past paused intervals so a resume does not count them.
        Clock::time_point lastPresent_;

        // When the outermost pause began, or the last step while paused.
        Clock::time_point pausedAt_;

        // Installed while run() is active; the tick for a delivered vblank.
        std::function<void(btl::RunLoop::Controller&, Clock::time_point)>
            onVblank_;

        // The latest delivered vblank, and whether its post is pending; set
        // off-thread by deliverVblank().
        std::atomic<Clock::rep> vblankTime_ = 0;
        std::atomic<bool> vblankPosted_ = false;

        // The last handled vblank; loop thread.
        Clock::rep lastVblank_ = 0;

        // Whether the backend was last told to deliver vblanks; loop thread.
        bool vblankWakesOn_ = false;
    };
}
