#pragma once

#include "model.h"
#include "state.h"

namespace synthanim
{
    /**
     * @brief Joint targets over time.
     *
     * Knots every `spacing` seconds from t0, interpolated by a smooth curve
     * that passes through every knot.
     */
    struct ControlSpline
    {
        double t0;
        double spacing;
        int knotCount;
        std::array<Controls, kMaxKnots> knots;
    };

    /**
     * @brief The controls at time t.
     *
     * Holds the end knots outside [t0, t0 + (knotCount - 1) * spacing].
     */
    Controls evaluate(ControlSpline const& spline, double t);

    /**
     * @brief Time of the last knot.
     */
    double endTime(ControlSpline const& spline);

    /**
     * @brief Clamps every knot into its joint's angle limits.
     */
    void clampToLimits(Model const& model, ControlSpline& spline);
} // namespace synthanim
