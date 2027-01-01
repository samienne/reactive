#include "glrendercontext.h"

#include "glplatform.h"
#include "glprogram.h"
#include "glshader.h"
#include "glvertexbuffer.h"
#include "glindexbuffer.h"
#include "gluniformbuffer.h"
#include "gltexture.h"
#include "glrenderbuffer.h"
#include "glerror.h"
#include "gltype.h"
#include "glblendmode.h"
#include "glpipeline.h"
#include "gluniformset.h"
#include "gldispatchedcontext.h"
#include "glfunctions.h"

#include "commandbuffer.h"
#include "rendercommand.h"
#include "shader.h"
#include "shaderinterface.h"
#include "buffer.h"
#include "debug.h"

#include "systemgl.h"

#include <algorithm>
#include <functional>

namespace ase
{

GlRenderContext::GlRenderContext(
        GlPlatform& platform,
        std::shared_ptr<GlDispatchedContext> fgContext,
        std::shared_ptr<GlDispatchedContext> bgContext
        ) :
    platform_(std::static_pointer_cast<GlPlatform>(platform.shared_from_this())),
    mainQueue_(std::make_shared<GlRenderQueue>(std::move(fgContext))),
    transferQueue_(platform.isBackgroundQueueEnabled()
            ? std::make_shared<GlRenderQueue>(std::move(bgContext))
            : mainQueue_),
    objectManager_(*this),
    defaultFramebuffer_(*this, nullptr),
    sharedFramebuffer_(*this)
{
    dispatch([this, bgEnabled=platform.isBackgroundQueueEnabled()]
            (Dispatched, GlFunctions const&)
    {
        std::cout << "GlVendor: " << glGetString(GL_VENDOR) << std::endl;
        std::cout << "GlRenderer: " << glGetString(GL_RENDERER) << std::endl;
        std::cout << "GlVersion: " << glGetString(GL_VERSION) << std::endl;
        std::cout << "BackgroundQueueEnabled: "
            << (bgEnabled ? "yes" : "no") << std::endl;

        GLint alignment = 0;
        glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &alignment);
        uniformBufferOffsetAlignment_ = alignment > 0
            ? static_cast<size_t>(alignment) : 256;
    });

    wait();
}

GlRenderContext::~GlRenderContext()
{
    mainQueue_->flush();
    transferQueue_->flush();
}

GlRenderQueue& GlRenderContext::getMainGlRenderQueue()
{
    return *mainQueue_;
}

GlRenderQueue const& GlRenderContext::getMainGlRenderQueue() const
{
    return *mainQueue_;
}

void GlRenderContext::validate(std::string_view msg) const
{
    validate(isValidationEnabled(), msg);
}

void GlRenderContext::validate(bool enabled, std::string_view msg)
{
    if (!enabled)
        return;

    auto err = glGetError();
    if (err != GL_NO_ERROR)
    {
        std::cout << "Error: " << msg << ": " << glErrorToString(err)
            << std::endl;
        glGetError();
    }
}

bool GlRenderContext::isValidationEnabled() const
{
    return true;
}

std::shared_ptr<RenderQueueImpl> GlRenderContext::getMainRenderQueue()
{
    return mainQueue_;
}

std::shared_ptr<RenderQueueImpl> GlRenderContext::getTransferQueue()
{
    return transferQueue_;
}

GlFramebuffer const& GlRenderContext::getDefaultFramebuffer() const
{
    return defaultFramebuffer_;
}

void GlRenderContext::dispatch(
        std::function<void(Dispatched, GlFunctions const&)> f)
{
    mainQueue_->dispatch(std::move(f));
}

void GlRenderContext::dispatchBg(
        std::function<void(Dispatched, GlFunctions const&)> f)
{
    transferQueue_->dispatch(std::move(f));
}

void GlRenderContext::wait() const
{
    mainQueue_->flush();
}

void GlRenderContext::waitBg() const
{
    transferQueue_->flush();
}

GlFramebuffer& GlRenderContext::getSharedFramebuffer(Dispatched)
{
    return sharedFramebuffer_;
}

std::vector<ShaderLanguage> const& GlRenderContext::getShaderLanguages()
    const
{
    static std::vector<ShaderLanguage> const languages = {
        ShaderLanguage::Glsl330
    };

    return languages;
}

std::shared_ptr<ShaderImpl> GlRenderContext::makeShaderImpl(
        ShaderStage stage,
        ShaderLanguage /*language*/,
        Buffer const& source)
{
    return objectManager_.makeShader(stage, source);
}

std::shared_ptr<ProgramImpl> GlRenderContext::makeProgramImpl(
        Shader const& vertexShader,
        Shader const& fragmentShader,
        ShaderInterface iface)
{
    return objectManager_.makeProgram(vertexShader, fragmentShader,
            std::move(iface));
}

std::shared_ptr<VertexBufferImpl> GlRenderContext::makeVertexBufferImpl()
{
    return objectManager_.makeVertexBuffer();
}

std::shared_ptr<IndexBufferImpl> GlRenderContext::makeIndexBufferImpl()
{
    return objectManager_.makeIndexBuffer();
}

std::shared_ptr<UniformBufferImpl> GlRenderContext::makeUniformBufferImpl()
{
    return objectManager_.makeUniformBuffer();
}

std::shared_ptr<TextureImpl> GlRenderContext::makeTextureImpl(
        Vector2i const& size, Format format)
{
    return objectManager_.makeTexture(size, format);
}

std::shared_ptr<RenderbufferImpl> GlRenderContext::makeRenderbufferImpl(
        Vector2i const& size, Format format)
{
    return objectManager_.makeRenderbuffer(size, format);
}

std::shared_ptr<FramebufferImpl> GlRenderContext::makeFramebufferImpl()
{
    return objectManager_.makeFramebuffer();
}

std::shared_ptr<PipelineImpl> GlRenderContext::makePipeline(
        Program program,
        VertexSpec spec,
        CullMode cullMode)
{
    return objectManager_.makePipeline(
            std::move(program),
            std::move(spec),
            cullMode);
}

std::shared_ptr<PipelineImpl> GlRenderContext::makePipelineWithBlend(
        Program program,
        VertexSpec spec,
        BlendMode srcFactor,
        BlendMode dstFactor,
        CullMode cullMode)
{
    return objectManager_.makePipelineWithBlend(
            std::move(program),
            std::move(spec),
            srcFactor,
            dstFactor,
            cullMode);
}

std::shared_ptr<UniformSetImpl> GlRenderContext::makeUniformSetImpl(
        ShaderInterface iface)
{
    return objectManager_.makeUniformSet(std::move(iface));
}

bool GlRenderContext::canReadback() const
{
    return true;
}

size_t GlRenderContext::getUniformBufferOffsetAlignment() const
{
    return uniformBufferOffsetAlignment_;
}

} // namespace

