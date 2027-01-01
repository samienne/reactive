#pragma once

#include "glframebuffer.h"
#include "globjectmanager.h"
#include "glrenderstate.h"
#include "glrenderqueue.h"

#include "rendercontextimpl.h"
#include "vector.h"

#include "asevisibility.h"

#include <optional>

namespace ase
{
    class VertexSpec;
    class GlPlatform;
    class GlDispatchedContext;

    class ASE_EXPORT GlRenderContext : public RenderContextImpl
    {
    public:
        GlRenderContext(
                GlPlatform& platform,
                std::shared_ptr<GlDispatchedContext> fgContext,
                std::shared_ptr<GlDispatchedContext> bgContext
                );

        ~GlRenderContext() override;

        GlRenderQueue& getMainGlRenderQueue();
        GlRenderQueue const& getMainGlRenderQueue() const;

        void validate(std::string_view msg) const;
        static void validate(bool enabled, std::string_view msg);
        bool isValidationEnabled() const;

        // From RenderContextImpl
        std::shared_ptr<RenderQueueImpl> getMainRenderQueue() override;
        std::shared_ptr<RenderQueueImpl> getTransferQueue() override;

        GlFramebuffer const& getDefaultFramebuffer() const;

    protected:
        friend class GlProgram;
        friend class GlTexture;
        friend class GlBuffer;
        friend class GlShader;
        friend class GlPlatform;
        friend class GlPipeline;
        friend class GlFramebuffer;
        friend class GlObjectManager;
        friend class GlUniformBuffer;
        friend class GlRenderbuffer;

        void dispatch(std::function<void(Dispatched, GlFunctions const&)> f);
        void dispatchBg(std::function<void(Dispatched, GlFunctions const&)> f);
        void wait() const;
        void waitBg() const;

        GlFramebuffer& getSharedFramebuffer(Dispatched);

        // From RenderContextImpl
        std::vector<ShaderLanguage> const& getShaderLanguages()
            const override;

        std::shared_ptr<ShaderImpl> makeShaderImpl(
                ShaderStage stage,
                ShaderLanguage language,
                Buffer const& source) override;

        std::shared_ptr<ProgramImpl> makeProgramImpl(
                Shader const& vertexShader,
                Shader const& fragmentShader,
                ShaderInterface iface) override;

        std::shared_ptr<VertexBufferImpl> makeVertexBufferImpl() override;

        std::shared_ptr<IndexBufferImpl> makeIndexBufferImpl() override;

        std::shared_ptr<UniformBufferImpl> makeUniformBufferImpl() override;

        std::shared_ptr<TextureImpl> makeTextureImpl(
                Vector2i const& size,
                Format format) override;

        std::shared_ptr<RenderbufferImpl> makeRenderbufferImpl(
                Vector2i const& size,
                Format format) override;

        std::shared_ptr<FramebufferImpl>
            makeFramebufferImpl() override;

        std::shared_ptr<PipelineImpl> makePipeline(
                Program program,
                VertexSpec spec,
                CullMode cullMode) override;

        std::shared_ptr<PipelineImpl> makePipelineWithBlend(
                Program program,
                VertexSpec spec,
                BlendMode srcFactor,
                BlendMode dstFactor,
                CullMode cullMode) override;

        std::shared_ptr<UniformSetImpl> makeUniformSetImpl(
                ShaderInterface iface) override;

        bool canReadback() const override;
        size_t getUniformBufferOffsetAlignment() const override;

    private:
        std::shared_ptr<GlPlatform> platform_;
        std::shared_ptr<GlRenderQueue> mainQueue_;
        std::shared_ptr<GlRenderQueue >transferQueue_;
        GlObjectManager objectManager_;
        GlFramebuffer defaultFramebuffer_;
        GlFramebuffer sharedFramebuffer_;
        Vector2i viewportSize_;
        size_t uniformBufferOffsetAlignment_ = 0;
    };
}

