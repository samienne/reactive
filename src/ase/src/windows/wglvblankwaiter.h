#pragma once

#include <windows.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <thread>

struct IDXGIOutput;

namespace ase
{
    /**
     * @brief Waits for the display's vblanks on a thread of its own.
     *
     * Waits on the compositor clock where Windows has it, and on the primary
     * output's `IDXGIOutput::WaitForVBlank` otherwise. While armed, every wake
     * is passed to `onVblank` on the waiter thread. Wakes that fail or come
     * much sooner than half a period apart a few times in a row mark the
     * waiter lost: it calls `onLost` on the waiter thread and stays
     * unavailable until `retry()`.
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
         * Any thread. False until the waiter thread has opened one.
         */
        bool isAvailable() const;

        /**
         * @brief Start or stop waking for vblanks.
         *
         * Any thread. A disarmed waiter blocks without waiting on vblanks.
         */
        void setArmed(bool armed);

        /**
         * @brief Set the refresh period a wake is checked against.
         *
         * Any thread.
         */
        void setPeriod(std::chrono::microseconds period);

        /**
         * @brief Reopen the vblank source after it was lost.
         *
         * Any thread; called on a display change.
         */
        void retry();

    private:
        using WaitForCompositorClock = DWORD (WINAPI*)(UINT,
                HANDLE const*,
                DWORD);

        void run();

        // Waits while armed until stopped (true) or the wakes fail (false).
        bool pace();

        // One vblank wait; false when it failed or was cut short.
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
        std::atomic<std::chrono::microseconds::rep> period_ = 16667;

        // Waiter thread only.
        HMODULE dcomp_ = nullptr;
        WaitForCompositorClock waitForCompositorClock_ = nullptr;
        HMODULE dxgi_ = nullptr;
        IDXGIOutput* output_ = nullptr;

        std::thread thread_;
    };
} // namespace ase
