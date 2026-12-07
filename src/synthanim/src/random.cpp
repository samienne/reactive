#include <synthanim/random.h>

#include <cmath>

namespace synthanim
{
    namespace
    {
        uint64_t splitMix64(uint64_t& state)
        {
            uint64_t z = (state += 0x9e3779b97f4a7c15ull);
            z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
            z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
            return z ^ (z >> 31);
        }
    } // namespace

    uint64_t Rng::next()
    {
        return splitMix64(s);
    }

    double Rng::uniform()
    {
        return double(next() >> 11) * 0x1.0p-53;
    }

    double Rng::normal()
    {
        double const pi = 3.14159265358979323846;
        double const u1 = 1.0 - uniform();
        double const u2 = uniform();
        return std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * pi * u2);
    }

    uint64_t seedFor(uint64_t base,
        uint32_t window,
        uint32_t iteration,
        uint32_t sample)
    {
        uint64_t state = base;
        uint64_t seed = splitMix64(state);
        state = seed ^ (uint64_t(window) << 32 | iteration);
        seed = splitMix64(state);
        state = seed ^ sample;
        return splitMix64(state);
    }
} // namespace synthanim
