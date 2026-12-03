#pragma once

#include <windows.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <optional>
#include <thread>

struct IDXGIOutput;

namespace ase
{
    /**
     * @brief Wakes on the display's vblanks.
     *
     * While armed, every wake is passed to `onVblank`. When the wakes stop
     * working the waiter becomes unavailable and calls `onLost`; it tries
     * again on `retry()` and every few seconds. Both callbacks run on a
     * thread of the waiter's own.
     */
    class VblankWaiter
    {
    public:
        using Clock = std::chrono::steady_clock;

        VblankWaiter(std::function<void(Clock::time_point)> onVblank,
                std::function<void()> onLost);
        ~VblankWaiter();

        VblankWaiter(VblankWaiter const&) = delete;
        VblankWaiter& operator=(VblankWaiter const&) = delete;

        /**
         * @brief Whether the waiter has a working vblank source.
         *
         * Any thread. A newly opened source counts only once a wait on it
         * has blocked and succeeded.
         */
        bool isAvailable() const;

        /**
         * @brief Start or stop waking for vblanks.
         *
         * Any thread. A disarmed waiter blocks without waiting on vblanks.
         */
        void setArmed(bool armed);

        /**
         * @brief Reopen the vblank source after it was lost.
         *
         * Any thread.
         */
        void retry();

    private:
        using WaitForCompositorClock = DWORD (WINAPI*)(UINT,
                HANDLE const*,
                DWORD);

        void run();

        // Waits while armed until stopped (true) or the wakes fail (false).
        bool pace();

        // One vblank wait: its wake time, or nullopt when it failed or did
        // not block.
        std::optional<Clock::time_point> wake();

        // One vblank wait; false when it failed.
        bool waitForVblank();

        bool openSource();
        void closeSource();

        std::function<void(Clock::time_point)> onVblank_;
        std::function<void()> onLost_;

        // Manual-reset events: stop, armed; auto-reset: retry.
        HANDLE stopEvent_ = nullptr;
        HANDLE armEvent_ = nullptr;
        HANDLE retryEvent_ = nullptr;

        std::atomic<bool> available_ = false;

        // Waiter thread only.
        HMODULE dcomp_ = nullptr;
        WaitForCompositorClock waitForCompositorClock_ = nullptr;
        HMODULE dxgi_ = nullptr;
        IDXGIOutput* output_ = nullptr;

        std::thread thread_;
    };
} // namespace ase
