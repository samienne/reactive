#include "glplatform.h"

#include <ase/cullmode.h>
#include <ase/dispatcher.h>
#include <ase/pipelineimpl.h>

#include <btl/visibility.h>

#include "systemgl.h"

namespace ase
{
    class GlRenderContext;
    struct GlFunctions;

    class GlPipeline : public PipelineImpl
    {
    public:
        GlPipeline(
                GlRenderContext& context,
                Program program,
                VertexSpec vertexSpec,
                CullMode cullMode);

        GlPipeline(
                GlRenderContext& context,
                Program program,
                VertexSpec vertexSpec,
                BlendMode srcFactor,
                BlendMode dstFactor,
                CullMode cullMode);

        GlPipeline(GlPipeline const& rhs) = default;
        GlPipeline(GlPipeline&& rhs) noexcept = default;

        GlPipeline& operator=(GlPipeline const& rhs) = default;
        GlPipeline& operator=(GlPipeline&& rhs) noexcept = default;

        bool operator==(GlPipeline const& rhs) const;
        bool operator!=(GlPipeline const& rhs) const;
        bool operator<(GlPipeline const& rhs) const;

        virtual Program const& getProgram() const override;
        VertexSpec const& getVertexSpec() const override;
        bool isBlendEnabled() const override;
        BlendMode getSrcFactor() const;
        BlendMode getDstFactor() const;
        CullMode getCullMode() const;

    private:
        Program program_;
        VertexSpec vertexSpec_;
        BlendMode srcFactor_;
        BlendMode dstFactor_;
        bool blendEnabled_;
        CullMode cullMode_;
    };
} // namespace ase

