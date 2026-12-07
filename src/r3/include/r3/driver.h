#pragma once

#include "pass.h"
#include "source.h"

#include "r3visibility.h"

#include <bq/signal/signal.h>
#include <bq/signal/signalcontext.h>

#include <chrono>
#include <cstdint>

namespace r3
{
    /**
     * @brief Evaluates a forward setup signal in a context of its own and
     * publishes it to a source a ForwardPass reads.
     *
     * For use without a window: a headless renderer or a test. In a window,
     * evaluate the signal in the window's context instead.
     */
    class R3_EXPORT Driver
    {
    public:
        explicit Driver(bq::signal::AnySignal<Forward> forward);

        Driver(Driver const&) = delete;
        Driver& operator=(Driver const&) = delete;

        /**
         * @brief Advances the signals by one frame of @p dt and sets the
         * slot when the setup changed.
         *
         * @return whether the setup changed.
         */
        bool update(std::chrono::microseconds dt = {});

        /**
         * @brief The latest setup, for a ForwardPass to read.
         */
        Source<Forward> slot() const;

    private:
        bq::signal::SignalContext<bq::signal::AnySignal<Forward>> context_;
        MutableSource<Forward> slot_;
        uint64_t frame_ = 0;
    };
} // namespace r3
