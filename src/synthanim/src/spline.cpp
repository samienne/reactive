#include <synthanim/spline.h>

#include <algorithm>
#include <cmath>

namespace synthanim
{
    double endTime(ControlSpline const& spline)
    {
        return spline.t0 + (spline.knotCount - 1) * spline.spacing;
    }

    Controls evaluate(ControlSpline const& spline, double t)
    {
        int const last = spline.knotCount - 1;
        if (last <= 0)
            return spline.knots[0];

        double const u =
            std::clamp((t - spline.t0) / spline.spacing, 0.0, double(last));
        int const i = std::min(int(std::floor(u)), last - 1);
        double const s = u - i;

        Controls const& p0 = spline.knots[std::max(i - 1, 0)];
        Controls const& p1 = spline.knots[i];
        Controls const& p2 = spline.knots[i + 1];
        Controls const& p3 = spline.knots[std::min(i + 2, last)];

        double const s2 = s * s;
        double const s3 = s2 * s;
        double const w0 = 0.5 * (-s3 + 2.0 * s2 - s);
        double const w1 = 0.5 * (3.0 * s3 - 5.0 * s2 + 2.0);
        double const w2 = 0.5 * (-3.0 * s3 + 4.0 * s2 + s);
        double const w3 = 0.5 * (s3 - s2);

        Controls out;
        for (int j = 0; j < kMaxJoints; ++j)
        {
            out.target[j] = w0 * p0.target[j] + w1 * p1.target[j]
                + w2 * p2.target[j] + w3 * p3.target[j];
        }
        return out;
    }

    void clampToLimits(Model const& model, ControlSpline& spline)
    {
        for (int i = 0; i < spline.knotCount; ++i)
        {
            for (int j = 0; j < model.jointCount; ++j)
            {
                Joint const& joint = model.joints[j];
                double& target = spline.knots[i].target[j];
                target = std::clamp(target, joint.minAngle, joint.maxAngle);
            }
        }
    }
} // namespace synthanim
