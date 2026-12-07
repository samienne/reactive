#pragma once

#include <cstdint>

namespace synthanim
{
    /**
     * @brief Deterministic random generator.
     *
     * Produces the same sequence on every platform and standard library.
     */
    struct Rng
    {
        uint64_t s;

        /**
         * @brief Uniform over all 64-bit values.
         */
        uint64_t next();

        /**
         * @brief Uniform in [0, 1).
         */
        double uniform();

        /**
         * @brief Standard normal.
         */
        double normal();
    };

    /**
     * @brief A seed for one sample of one search iteration.
     *
     * Independent of which thread draws it.
     */
    uint64_t seedFor(uint64_t base,
        uint32_t window,
        uint32_t iteration,
        uint32_t sample);
} // namespace synthanim
