#pragma once

#include "platformbase.h"

#include "asevisibility.h"

#include <btl/runloop.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace ase
{
    class Platform;
    class WindowBase;

    class ASE_EXPORT DummyPlatform : public PlatformBase
    {
    public:
        explicit DummyPlatform(btl::RunLoop& loop);

        Window makeWindow(RenderContext& context, Vector2i size,
                bool headless) override;
        RenderContext makeRenderContext() override;

        /**
         * @brief Set the refresh period the frame times are paced to.
         *
         * Takes effect from the next tick; the default is 16667 us.
         */
        void setRefreshPeriod(std::chrono::microseconds period);

        /**
         * @brief Set the vblank the frame times are aligned to.
         *
         * Takes effect from the next tick; the default is none.
         */
        void setVblank(std::optional<Clock::time_point> vblank);

        /**
         * @brief Let vblank wakes pace the loop, as a backend with a vblank
         * waiter does.
         *
         * Off by default. Any thread; after turning them off, call
         * `requestFrame()` so a tick waiting for a wake moves to the timer.
         */
        void setVblankWakesEnabled(bool enabled);

        /**
         * @brief Whether the loop is waiting for vblank wakes.
         *
         * Any thread.
         */
        bool areVblankWakesOn() const;

        /**
         * @brief Deliver a vblank at `time` to the loop.
         *
         * Any thread.
         */
        void vblank(Clock::time_point time);

        /**
         * @brief The intended present time of the last frame.
         *
         * Loop thread only.
         */
        using PlatformBase::lastPresentTime;

    protected:
        void handleEvents() override;
        DisplayTiming displayTiming() override;
        bool hasVblankWakes() override;
        void setVblankWakes(bool on) override;
        std::vector<std::weak_ptr<WindowBase>>& getRenderWindows() override;

    private:
        std::vector<std::weak_ptr<WindowBase>> renderWindows_;
        std::chrono::microseconds period_ = DisplayTiming{}.period;
        std::optional<Clock::time_point> vblank_;
        std::atomic<bool> wakesEnabled_ = false;
        std::atomic<bool> wakesOn_ = false;
    };

    /**
     * @brief Construct a headless platform explicitly, independent of the
     * build's default backend.
     *
     * `makeDefaultPlatform()` selects the OS backend; this always gives the
     * dummy one. `loop` is injected and must outlive the returned platform.
     */
    ASE_EXPORT Platform makeDummyPlatform(btl::RunLoop& loop);

} // namespace ase

