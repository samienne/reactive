#pragma once

#include "conditions.h"
#include "cost.h"
#include "dynamics.h"
#include "model.h"
#include "state.h"
#include "terrain.h"

#include <cstdint>
#include <optional>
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
     * @brief A search window's start: its committed step and rows.
     *
     * goal and drive are empty in a version 1 file.
     */
    struct EpisodeWindow
    {
        uint32_t step = 0;
        std::vector<float> row;
        std::vector<float> goal;
        std::vector<float> drive;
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
     * @brief The current episode version, which new recordings carry.
     *
     * Version 3 has the layout of version 2; its recovered label is the
     * windowed rest test of hasRecovered, where versions 1 and 2 judged
     * the final state alone.
     */
    constexpr uint32_t kEpisodeVersion = 3;

    /**
     * @brief The contents of an episode file.
     *
     * A state row is time, q[dofs], v[dofs], contact[contacts] (1 when
     * active, else 0), normalForce[contacts] and the stability margin
     * (NaN without support): rowSize(dofs, contacts) floats. Contacts are
     * heel, ball and toe tip per foot.
     *
     * Each state row has a goal row and a drive row, in goals and drives
     * (see episodeGoalRow and episodeDriveRow). parameters is the
     * character block of version parameterVersion (see
     * episodeParameters). A version 1 file has no goals, drives or
     * parameters, and feet and actuated are 0.
     */
    struct Episode
    {
        uint32_t version = kEpisodeVersion;
        uint32_t dofs = 0;
        uint32_t contacts = 0;
        uint32_t feet = 0;
        uint32_t actuated = 0;
        EpisodeConfig config;
        EpisodeLabels labels;
        uint32_t parameterVersion = 0;
        std::vector<float> parameters;
        std::vector<float> states;
        std::vector<float> goals;
        std::vector<float> drives;
        std::vector<EpisodeWindow> windows;
        std::vector<EpisodeRollout> rollouts;
    };

    /**
     * @brief The layout version of episodeParameters.
     */
    constexpr uint32_t kEpisodeParameterVersion = 2;

    /**
     * @brief Floats per state row.
     */
    uint32_t rowSize(uint32_t dofs, uint32_t contacts);

    /**
     * @brief Floats per goal row.
     */
    uint32_t goalRowSize(uint32_t feet);

    /**
     * @brief Floats per drive row.
     */
    uint32_t driveRowSize(uint32_t actuated);

    /**
     * @brief Number of actuated joints.
     */
    uint32_t actuatedCount(Model const& model);

    /**
     * @brief The goal at the state, in the character frame.
     *
     * The stand height, the swing foot (-1 for none), then per foot a
     * present flag, its heel target's x minus the root's x and the time
     * until its goal time: the step foot's footGoal, the close foot's
     * closeGoal, zeros for other feet. goalRowSize(footCount) floats.
     */
    std::vector<float> episodeGoalRow(Model const& model,
        Goal const& goal,
        State const& state);

    /**
     * @brief The committed drive: PD targets and stiffness scale.
     *
     * The target of each actuated joint in joint order, then the factor
     * on every joint's kp. driveRowSize(actuatedCount) floats.
     */
    std::vector<float> episodeDriveRow(Model const& model,
        Controls const& controls,
        float stiffnessScale);

    /**
     * @brief The character parameter block.
     *
     * Layout kEpisodeParameterVersion: height, total mass, gravity,
     * effort, kpScale, kdScale, bodyCount, jointCount, then per body
     * length and mass, then per joint strength, kp, kd, restAngle,
     * minAngle and maxAngle. Version 2 appends the motor noise seed
     * as four 16-bit integer floats, least significant first. Later
     * layouts only append.
     */
    std::vector<float> episodeParameters(Model const& model,
        double height,
        double effort,
        uint64_t noiseSeed);

    /**
     * @brief The motor noise seed of a parameter block.
     *
     * Empty when the block's version predates the seed or the block is
     * malformed.
     */
    std::optional<uint64_t> episodeNoiseSeed(uint32_t parameterVersion,
        std::vector<float> const& parameters);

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
     * @brief The committed states of an episode's state rows.
     *
     * Time, q and v of each row, in double; empty when the rows do not
     * match rowSize(dofs, contacts).
     */
    std::vector<State> episodeStates(Episode const& episode);

    /**
     * @brief Writes an episode of episode.version, little-endian.
     *
     * False when episode.version is not 1 to kEpisodeVersion, when the
     * rows do not match the row sizes of dofs, contacts, feet and
     * actuated, or on an I/O error.
     *
     * Version 1 leaves out feet, actuated, the two row sizes after them,
     * the parameters and the goal and drive rows; versions 2 and 3 share
     * the layout below.
     *
     * The file is the magic SAEP, then u32 version, dofs, contacts, state
     * count, window count, rollout count, row size, feet, actuated, goal
     * row size and drive row size; the config and labels fields in
     * declaration order; u32 parameter version, u32 parameter count and
     * the parameters; per state its state, goal and drive rows; per
     * window a u32 step and its three rows; per rollout its fields in
     * declaration order. All floats are float32.
     */
    bool writeEpisode(std::string const& path, Episode const& episode);

    /**
     * @brief Reads a file written by writeEpisode.
     *
     * False on an I/O error, a different magic, an unknown version, or a
     * short file.
     */
    bool readEpisode(std::string const& path, Episode& episode);
} // namespace synthanim
