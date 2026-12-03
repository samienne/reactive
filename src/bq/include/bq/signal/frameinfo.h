#pragma once

#include "bq/bqvisibility.h"

#include <chrono>
#include <stdint.h>

namespace bq::signal
{
    class BQ_EXPORT FrameInfo
    {
    public:
        inline FrameInfo(uint64_t frameId, std::chrono::microseconds dt,
                bool continuous = false) :
            frameId_(frameId),
            dt_(dt),
            continuous_(continuous)
        {
        }

        inline uint64_t getFrameId() const
        {
            return frameId_;
        }

        inline std::chrono::microseconds getDeltaTime() const
        {
            return dt_;
        }

        /**
         * @brief Whether this frame continues the previous one with no idle
         * time in between, so `dt` can be stepped across.
         */
        inline bool isContinuous() const
        {
            return continuous_;
        }

    private:
        uint64_t frameId_;
        std::chrono::microseconds dt_;
        bool continuous_;
    };
} // bq::signal

