#include <synthanim/sampler.h>

#include <cmath>

namespace synthanim
{
    namespace
    {
        constexpr double kKnotTolerance = 1e-6;
    } // namespace

    std::array<double, kMaxJoints> SamplerConfig::uniformSigma(double sigma)
    {
        std::array<double, kMaxJoints> result;
        result.fill(sigma);
        return result;
    }

    ControlSpline restProposal(ProposalContext const& context)
    {
        ControlSpline spline{};
        spline.t0 = context.time;
        spline.spacing = context.config->knotSpacing;
        spline.knotCount = context.config->horizonKnots;
        Controls const rest = restControls(*context.model);
        for (int i = 0; i < spline.knotCount; ++i)
            spline.knots[i] = rest;
        return spline;
    }

    ControlSpline shiftedBestProposal(ProposalContext const& context)
    {
        ControlSpline spline = restProposal(context);
        if (!context.previousBest)
            return spline;

        ControlSpline const& previous = *context.previousBest;
        int const last = previous.knotCount - 1;
        for (int i = 0; i < spline.knotCount; ++i)
        {
            double const t = spline.t0 + i * spline.spacing;
            double const u = (t - previous.t0) / previous.spacing;
            double const nearest = std::round(u);
            if (std::abs(u - nearest) < kKnotTolerance)
            {
                if (nearest <= last)
                {
                    spline.knots[i] = previous.knots[int(nearest)];
                }
            }
            else if (u < last)
            {
                spline.knots[i] = evaluate(previous, t);
            }
        }
        return spline;
    }

    void perturb(ControlSpline& spline,
        SamplerConfig const& config,
        int sample,
        Rng& rng)
    {
        double const scale =
            config.sigmaScales[std::size_t(sample % config.sigmaScaleCount)];
        for (int i = 1; i < spline.knotCount; ++i)
        {
            for (int j = 0; j < kMaxJoints; ++j)
            {
                spline.knots[i].target[j] +=
                    scale * config.sigma[j] * rng.normal();
            }
        }
    }
} // namespace synthanim
