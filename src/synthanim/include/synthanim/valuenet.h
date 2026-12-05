#pragma once

#include <Eigen/Dense>

#include <cstdint>
#include <string>
#include <vector>

namespace synthanim
{
    /**
     * @brief Features the value network reads from an episode state row.
     *
     * q without the root x, v, the contact flags, the normal forces, the
     * margin (0 without support), a support flag (1 with a finite margin)
     * and the effort: 2 * dofs + 2 * contacts + 2 floats.
     */
    uint32_t valueFeatureCount(uint32_t dofs, uint32_t contacts);

    /**
     * @brief Writes the features of a state row (see episode.h) to out.
     *
     * tools/synthanim/train_value.py mirrors it in value_features.
     */
    void valueFeatures(float const* row,
        uint32_t dofs,
        uint32_t contacts,
        float effort,
        float* out);

    enum class Activation
    {
        Linear,
        Tanh,
        Relu,
        Sigmoid,
    };

    /**
     * @brief A small multilayer perceptron trained to predict the chance
     * that an episode does not recover from a state.
     *
     * The file is written by tools/synthanim/train_value.py: whitespace
     * separated text,
     *
     *     synthanim-valuenet 1
     *     dofs D contacts C inputs N
     *     mean N floats
     *     std N floats
     *     layers L
     *
     * then per layer "IN OUT ACTIVATION" (linear, tanh, relu or sigmoid),
     * OUT x IN weights row by row and OUT biases. Inputs are normalised
     * as (x - mean) / std.
     *
     * evaluate does not allocate; it writes member scratch buffers, so
     * one instance must not be evaluated from two threads at once.
     */
    class ValueNet
    {
    public:
        /**
         * @brief Loads a file; false on an I/O or format error.
         */
        bool load(std::string const& path);

        uint32_t dofs() const;
        uint32_t contacts() const;
        uint32_t inputCount() const;

        /**
         * @brief The output for inputCount() raw (unnormalised) features.
         */
        double evaluate(float const* features) const;

        /**
         * @brief valueFeatures, then evaluate.
         */
        double evaluateRow(float const* row, float effort) const;

    private:
        struct Layer
        {
            Eigen::MatrixXd weights;
            Eigen::VectorXd bias;
            Activation activation = Activation::Linear;
        };

        uint32_t dofs_ = 0;
        uint32_t contacts_ = 0;
        Eigen::VectorXd mean_;
        Eigen::VectorXd invStd_;
        std::vector<Layer> layers_;
        mutable std::vector<float> features_;
        mutable Eigen::VectorXd input_;
        mutable std::vector<Eigen::VectorXd> activations_;
    };
} // namespace synthanim
