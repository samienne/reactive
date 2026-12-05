#include "synthanim/valuenet.h"

#include <cmath>
#include <fstream>

namespace synthanim
{
    namespace
    {
        bool parseActivation(std::string const& name, Activation& out)
        {
            if (name == "linear")
            {
                out = Activation::Linear;
            }
            else if (name == "tanh")
            {
                out = Activation::Tanh;
            }
            else if (name == "relu")
            {
                out = Activation::Relu;
            }
            else if (name == "sigmoid")
            {
                out = Activation::Sigmoid;
            }
            else
            {
                return false;
            }
            return true;
        }

        bool expect(std::istream& in, char const* word)
        {
            std::string token;
            return bool(in >> token) && token == word;
        }

        void activate(Eigen::VectorXd& x, Activation activation)
        {
            switch (activation)
            {
            case Activation::Linear:
                break;
            case Activation::Tanh:
                x = x.array().tanh();
                break;
            case Activation::Relu:
                x = x.cwiseMax(0.0);
                break;
            case Activation::Sigmoid:
                x = (1.0 + (-x.array()).exp()).inverse();
                break;
            }
        }
    } // namespace

    uint32_t valueFeatureCount(uint32_t dofs, uint32_t contacts)
    {
        return 2 * dofs + 2 * contacts + 2;
    }

    void valueFeatures(float const* row,
        uint32_t dofs,
        uint32_t contacts,
        float effort,
        float* out)
    {
        float const* q = row + 1;
        float const* v = q + dofs;
        float const* contact = v + dofs;
        float const margin = contact[2 * contacts];
        for (uint32_t k = 1; k < dofs; ++k)
        {
            *out++ = q[k];
        }
        for (uint32_t k = 0; k < dofs; ++k)
        {
            *out++ = v[k];
        }
        for (uint32_t c = 0; c < 2 * contacts; ++c)
        {
            *out++ = contact[c];
        }
        bool const support = std::isfinite(margin);
        *out++ = support ? margin : 0.0f;
        *out++ = support ? 1.0f : 0.0f;
        *out = effort;
    }

    bool ValueNet::load(std::string const& path)
    {
        std::ifstream in(path);
        uint32_t version = 0;
        uint32_t inputs = 0;
        uint32_t layerCount = 0;
        if (!expect(in, "synthanim-valuenet") || !(in >> version)
            || version != 1 || !expect(in, "dofs") || !(in >> dofs_)
            || !expect(in, "contacts") || !(in >> contacts_)
            || !expect(in, "inputs") || !(in >> inputs)
            || inputs != valueFeatureCount(dofs_, contacts_))
        {
            return false;
        }
        mean_.resize(inputs);
        invStd_.resize(inputs);
        if (!expect(in, "mean"))
        {
            return false;
        }
        for (uint32_t i = 0; i < inputs; ++i)
        {
            in >> mean_[i];
        }
        if (!expect(in, "std"))
        {
            return false;
        }
        for (uint32_t i = 0; i < inputs; ++i)
        {
            double std = 0.0;
            in >> std;
            invStd_[i] = 1.0 / std;
        }
        if (!expect(in, "layers") || !(in >> layerCount) || layerCount == 0)
        {
            return false;
        }
        layers_.assign(layerCount, Layer{});
        activations_.assign(layerCount, Eigen::VectorXd());
        Eigen::Index width = inputs;
        for (uint32_t l = 0; l < layerCount; ++l)
        {
            Layer& layer = layers_[l];
            Eigen::Index inSize = 0;
            Eigen::Index outSize = 0;
            std::string activation;
            if (!(in >> inSize >> outSize >> activation) || inSize != width
                || outSize <= 0
                || !parseActivation(activation, layer.activation))
            {
                return false;
            }
            layer.weights.resize(outSize, inSize);
            layer.bias.resize(outSize);
            for (Eigen::Index r = 0; r < outSize; ++r)
            {
                for (Eigen::Index c = 0; c < inSize; ++c)
                {
                    in >> layer.weights(r, c);
                }
            }
            for (Eigen::Index r = 0; r < outSize; ++r)
            {
                in >> layer.bias[r];
            }
            activations_[l].resize(outSize);
            width = outSize;
        }
        features_.assign(inputs, 0.0f);
        input_.resize(inputs);
        return bool(in) && width == 1 && invStd_.allFinite();
    }

    uint32_t ValueNet::dofs() const
    {
        return dofs_;
    }

    uint32_t ValueNet::contacts() const
    {
        return contacts_;
    }

    uint32_t ValueNet::inputCount() const
    {
        return uint32_t(mean_.size());
    }

    double ValueNet::evaluate(float const* features) const
    {
        Eigen::Map<Eigen::VectorXf const> raw(features, input_.size());
        input_ = (raw.cast<double>() - mean_).cwiseProduct(invStd_);
        Eigen::VectorXd const* x = &input_;
        for (std::size_t l = 0; l < layers_.size(); ++l)
        {
            Layer const& layer = layers_[l];
            Eigen::VectorXd& out = activations_[l];
            out.noalias() = layer.weights * *x;
            out += layer.bias;
            activate(out, layer.activation);
            x = &out;
        }
        return (*x)[0];
    }

    double ValueNet::evaluateRow(float const* row, float effort) const
    {
        valueFeatures(row, dofs_, contacts_, effort, features_.data());
        return evaluate(features_.data());
    }
} // namespace synthanim
