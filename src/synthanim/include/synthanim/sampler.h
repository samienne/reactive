#pragma once

#include "cost.h"
#include "model.h"
#include "random.h"
#include "spline.h"
#include "state.h"

#include <functional>

namespace synthanim
{
    constexpr int kMaxSigmaScales = 4;

    /**
     * @brief Search parameters.
     *
     * Samples per iteration, iterations per window, the control knots and
     * their noise, and the time step. Sample s of an iteration draws its
     * noise with sigma times sigmaScales[s % sigmaScaleCount].
     */
    struct SamplerConfig
    {
        int samples = 64;
        int iterations = 16;
        double knotSpacing = 0.1;
        int horizonKnots = 9;
        std::array<double, kMaxJoints> sigma = uniformSigma(0.1);
        std::array<double, kMaxSigmaScales> sigmaScales = { 1.0, 0.3, 0.1 };
        int sigmaScaleCount = 3;
        uint64_t seed = 1;
        double dt = 0.001;

        static std::array<double, kMaxJoints> uniformSigma(double sigma);
    };

    /**
     * @brief What a proposal sees when it is asked for a window's spline.
     *
     * previousBest is null for the first window.
     */
    struct ProposalContext
    {
        Model const* model;
        State const* state;
        Goal const* goal;
        SamplerConfig const* config;
        double time;
        ControlSpline const* previousBest;
    };

    /**
     * @brief Produces the nominal spline of a window, starting at
     * context.time.
     */
    using Proposal = std::function<ControlSpline(ProposalContext const&)>;

    /**
     * @brief Every knot at the rest angles.
     */
    ControlSpline restProposal(ProposalContext const& context);

    /**
     * @brief The previous best, resampled from context.time on.
     *
     * Knot i takes the previous best's controls at context.time + i *
     * spacing; knots past the previous best's end are at the rest angles.
     * restProposal for the first window.
     */
    ControlSpline shiftedBestProposal(ProposalContext const& context);

    /**
     * @brief Adds normal noise to every knot but the first, scaled for
     * sample as SamplerConfig describes.
     */
    void perturb(ControlSpline& spline,
        SamplerConfig const& config,
        int sample,
        Rng& rng);
} // namespace synthanim
