#pragma once

#include "conditions.h"
#include "dynamics.h"
#include "model.h"
#include "state.h"
#include "terrain.h"

#include <cstdint>
#include <string>
#include <vector>

namespace synthanim
{
    /**
     * @brief The settings an episode was searched with.
     *
     * logVersion is the rollout log version, which stands for the model
     * and search revision.
     */
    struct EpisodeConfig
    {
        uint64_t seed = 0;
        float effort = 0.0f;
        uint32_t hasPush = 0;
        float pushTime = 0.0f;
        float pushDuration = 0.0f;
        float pushForce = 0.0f;
        int32_t pushBody = 0;
        float reactionDelay = 0.0f;
        float motorNoise = 0.0f;
        uint32_t samples = 0;
        uint32_t iterations = 0;
        uint32_t robust = 0;
        float duration = 0.0f;
        float stateInterval = 0.0f;
        uint32_t logVersion = 0;
    };

    /**
     * @brief Outcome labels of an episode.
     *
     * fallTime is -1 when no committed state fell. minMargin is over the
     * whole episode.
     */
    struct EpisodeLabels
    {
        uint32_t recovered = 0;
        uint32_t fell = 0;
        float fallTime = -1.0f;
        float minMargin = 0.0f;
        float finalPitch = 0.0f;
    };

    /**
     * @brief A search window's start: its committed step and state row.
     */
    struct EpisodeWindow
    {
        uint32_t step = 0;
        std::vector<float> row;
    };

    /**
     * @brief One sampled rollout of the search.
     *
     * flags bit 0: fell within the horizon.
     */
    struct EpisodeRollout
    {
        uint32_t window = 0;
        uint16_t iteration = 0;
        uint16_t sample = 0;
        uint32_t flags = 0;
        uint32_t stepsRun = 0;
        float cost = 0.0f;
        float minMargin = 0.0f;
    };

    /**
     * @brief The contents of an episode file.
     *
     * A state row is time, q[dofs], v[dofs], contact[contacts] (1 when
     * active, else 0), normalForce[contacts] and the stability margin
     * (NaN without support): rowSize(dofs, contacts) floats.
     */
    struct Episode
    {
        uint32_t dofs = 0;
        uint32_t contacts = 0;
        EpisodeConfig config;
        EpisodeLabels labels;
        std::vector<float> states;
        std::vector<EpisodeWindow> windows;
        std::vector<EpisodeRollout> rollouts;
    };

    constexpr uint32_t kEpisodeVersion = 1;

    /**
     * @brief Floats per state row.
     */
    uint32_t rowSize(uint32_t dofs, uint32_t contacts);

    /**
     * @brief The state row of committed state i.
     *
     * The normal forces come from re-simulating the step from it with
     * controls[i] and the push, without motor noise.
     */
    std::vector<float> episodeRow(Model const& model,
        Terrain const& terrain,
        std::vector<State> const& states,
        std::vector<Controls> const& controls,
        Push const* push,
        std::size_t i);

    /**
     * @brief Labels of a committed motion.
     */
    EpisodeLabels episodeLabels(Model const& model,
        Terrain const& terrain,
        std::vector<State> const& states);

    /**
     * @brief Writes the episode, little-endian; false on an I/O error.
     *
     * The file is the magic SAEP, then u32 version, dofs, contacts, state
     * count, window count, rollout count and row size; the config and
     * labels fields in declaration order; the state rows; per window a u32
     * step and its row; per rollout its fields in declaration order. All
     * floats are float32.
     */
    bool writeEpisode(std::string const& path, Episode const& episode);

    /**
     * @brief Reads a file written by writeEpisode.
     *
     * False on an I/O error, a different magic or version, or a short
     * file.
     */
    bool readEpisode(std::string const& path, Episode& episode);
} // namespace synthanim
