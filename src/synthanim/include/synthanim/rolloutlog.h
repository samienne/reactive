#pragma once

#include "conditions.h"
#include "cost.h"
#include "model.h"
#include "spline.h"
#include "state.h"
#include "terrain.h"

#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace synthanim
{
    /**
     * @brief Bits of RolloutRecord::flags.
     *
     * Improved: the sample beat the best of its window so far. Final: the
     * rollout the window committed from; exactly one per window.
     */
    enum RolloutFlags : uint32_t
    {
        kRolloutFell = 1u << 0,
        kRolloutImproved = 1u << 1,
        kRolloutFinal = 1u << 2
    };

    /**
     * @brief One scored rollout.
     *
     * With the model and terrain it was run on, the trajectory can be
     * regenerated exactly by stepping. steps is the horizon asked for;
     * stepsRun is below it when the motion fell. Sample 0 of iteration 0 is
     * the window's starting spline.
     *
     * With a robust evaluation, cost combines the noise realisations and
     * stepsRun, end and the fell flag are realisation 0's; these records
     * cannot be regenerated, as the log lacks the search seed.
     */
    struct RolloutRecord
    {
        uint32_t modelId;
        uint32_t goalId;
        uint32_t window;
        uint32_t iteration;
        uint32_t sample;
        uint32_t flags;
        State start;
        ControlSpline spline;
        double dt;
        int32_t steps;
        int32_t stepsRun;
        CostTerms cost;
        State end;
    };

    /**
     * @brief The model and terrain a set of rollouts ran on.
     */
    struct ModelRecord
    {
        Model model;
        Terrain terrain;
    };

    /**
     * @brief The goal, weights and conditions of a set of rollouts.
     */
    struct GoalRecord
    {
        Goal goal;
        CostWeights weights;
        Conditions conditions;
    };

    /**
     * @brief The layout a log was written with.
     *
     * A log is only readable by a build whose version, byte order,
     * constants and record sizes match. byteOrder is 0x01020304 in the
     * writer's order; version changes with every change of record layout.
     */
    struct RolloutLogHeader
    {
        uint32_t version;
        uint32_t byteOrder;
        uint32_t maxBodies;
        uint32_t maxJoints;
        uint32_t maxDof;
        uint32_t maxContacts;
        uint32_t maxProbes;
        uint32_t maxKnots;
        uint32_t maxBoxes;
        uint32_t termCount;
        uint32_t modelRecordSize;
        uint32_t goalRecordSize;
        uint32_t rolloutRecordSize;
    };

    /**
     * @brief The header this build writes and accepts.
     */
    RolloutLogHeader currentRolloutLogHeader();

    /**
     * @brief Writes a binary log of rollouts, for one thread.
     *
     * The same records always produce the same bytes. Read it back with
     * readRolloutLog.
     */
    class RolloutLog
    {
    public:
        explicit RolloutLog(std::string const& path);

        RolloutLog(RolloutLog const&) = delete;
        RolloutLog& operator=(RolloutLog const&) = delete;

        bool isOpen() const;

        /**
         * @brief Writes a model record.
         *
         * @return Its id: the number of model records written before it.
         */
        uint32_t writeModel(Model const& model, Terrain const& terrain);

        /**
         * @brief Writes a goal record.
         *
         * @return Its id: the number of goal records written before it.
         */
        uint32_t writeGoal(Goal const& goal,
            CostWeights const& weights,
            Conditions const& conditions = {});

        void writeRollout(RolloutRecord const& record);

    private:
        void writeRecord(uint32_t tag);

        std::ofstream file_;
        std::string buffer_;
        uint32_t modelCount_ = 0;
        uint32_t goalCount_ = 0;
    };

    /**
     * @brief Everything read from a log.
     */
    struct RolloutLogContents
    {
        RolloutLogHeader header;
        std::vector<ModelRecord> models;
        std::vector<GoalRecord> goals;
        std::vector<RolloutRecord> rollouts;
    };

    /**
     * @brief Reads a log written by RolloutLog.
     *
     * @return False when the file is missing, was written with another
     * header or is truncated; contents then holds what was read before the
     * error, so a header that differs from currentRolloutLogHeader() tells
     * why.
     */
    bool readRolloutLog(std::string const& path, RolloutLogContents& contents);
} // namespace synthanim
