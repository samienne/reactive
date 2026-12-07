#pragma once

#include <synthanim/model.h>
#include <synthanim/state.h>
#include <synthanim/terrain.h>

#include <istream>
#include <optional>
#include <string>
#include <vector>

namespace animview
{
    /**
     * @brief A trajectory file written by the synthanim tools (format 2).
     */
    struct Trajectory
    {
        synthanim::Model model;
        synthanim::Terrain terrain;
        double dt = 0.0;
        std::vector<synthanim::State> states;
    };

    /**
     * @brief Parses a trajectory; returns nothing and sets @p error when the
     * input is malformed.
     *
     * The model is rebuilt with synthanim::makeHumanBiped from the header's
     * height and mass, the only model the format names. Row values are
     * placed by the names on the columns line, which must name each of the
     * model's coordinates once. Rows must be dt apart.
     */
    std::optional<Trajectory> parseTrajectory(
            std::istream& in,
            std::string& error);

    /**
     * @brief parseTrajectory() of the file at @p path.
     */
    std::optional<Trajectory> readTrajectory(
            std::string const& path,
            std::string& error);
} // namespace animview
