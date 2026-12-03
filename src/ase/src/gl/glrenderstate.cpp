#include "glrenderstate.h"

#include "glusage.h"
#include "gluniformbuffer.h"
#include "gluniformset.h"
#include "glprogram.h"
#include "glfragmentshader.h"
#include "glvertexshader.h"
#include "glvertexbuffer.h"
#include "glindexbuffer.h"
#include "gltexture.h"
#include "glerror.h"
#include "gltype.h"
#include "glblendmode.h"
#include "glpipeline.h"
#include "gldispatchedcontext.h"
#include "glrendercontext.h"

#include "basicfence.h"
#include "rendercommand.h"
#include "commandbuffer.h"

#include "debug.h"

#include "systemgl.h"

#include <btl/async.h>

#include <tracy/Tracy.hpp>

#include <algorithm>
#include <exception>
#include <optional>
#include <variant>

namespace ase
{

namespace
{
    bool compareCommand(RenderCommand const& c1, RenderCommand const& c2)
    {
        assert(std::holds_alternative<DrawCommand>(c1) &&
                std::holds_alternative<DrawCommand>(c2));

        DrawCommand const& d1 = std::get<DrawCommand>(c1);
        DrawCommand const& d2 = std::get<DrawCommand>(c2);

        if (d1.getFramebuffer() != d2.getFramebuffer())
        {
            return d1.getFramebuffer() < d2.getFramebuffer();
        }

        GlPipeline const& pipeline1 = d1.getPipeline().getImpl<GlPipeline>();
        GlPipeline const& pipeline2 = d2.getPipeline().getImpl<GlPipeline>();

        if (pipeline1.isBlendEnabled() != pipeline2.isBlendEnabled())
            return pipeline2.isBlendEnabled();

        if (pipeline1.isBlendEnabled())
        {
            // Back to front: under GL_LESS a larger z is farther.
            if (d1.getZ() != d2.getZ())
                return d1.getZ() > d2.getZ();
        }

        // Sort by textures
        if (d1.getTextures() != d2.getTextures())
            return d1.getTextures() < d2.getTextures();

        // Sort by program
        if (pipeline1.getProgram() != pipeline2.getProgram())
            return pipeline1.getProgram() < pipeline2.getProgram();

        // Sort by VertexBuffer
        if (d1.getVertexBuffer() != d2.getVertexBuffer())
            return d1.getVertexBuffer() < d2.getVertexBuffer();

        if (d1.getIndexBuffer() != d2.getIndexBuffer())
            return d1.getIndexBuffer() < d2.getIndexBuffer();

        // Sort by uniforms
        if (d1.getUniforms() != d2.getUniforms())
            return d1.getUniforms() < d2.getUniforms();

        return d1.getZ() > d2.getZ();
    }

    bool hasGlExtensions(GlFunctions const& gl, std::string const& name)
    {
        GLint extensionCount = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &extensionCount);

        for (int i = 0; i < extensionCount; ++i)
        {
            if(strcmp(reinterpret_cast<char const*>(
                            gl.glGetStringi(GL_EXTENSIONS, i)), name.c_str()) == 0)
            {
                return true;
            }
        }

        return false;
    }

    std::optional<ReadbackImage> readPixels(Vector2i size)
    {
        if (size[0] < 0 || size[1] < 0)
            return std::nullopt;

        auto const rowBytes = static_cast<size_t>(size[0]) * 4u;
        auto const rows = static_cast<size_t>(size[1]);

        ReadbackImage image;
        image.size = size;
        image.pixels.resize(rowBytes * rows);

        if (image.pixels.empty())
            return image;

        while (glGetError() != GL_NO_ERROR)
        {
        }

        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, size[0], size[1], GL_RGBA, GL_UNSIGNED_BYTE,
                image.pixels.data());

        if (glGetError() != GL_NO_ERROR)
            return std::nullopt;

        auto* top = image.pixels.data();
        auto* bottom = top + rowBytes * (rows - 1);
        while (top < bottom)
        {
            std::swap_ranges(top, top + rowBytes, bottom);
            top += rowBytes;
            bottom -= rowBytes;
        }

        return image;
    }
} // anonymous namespace


GlRenderState::GlRenderState(GlDispatchedContext& dispatcher) :
    dispatcher_(dispatcher),
    drain_(std::make_shared<FenceDrain>())
{
    dispatcher_.dispatch([](Dispatched, GlFunctions const& gl)
    {
        glEnable(GL_DEPTH_TEST);

        GLint srgbEnabled = 0;
#ifdef GL_EXT_framebuffer_sRGB
        if (hasGlExtensions(gl, "GL_ARB_framebuffer_sRGB"))
        {
            GLenum err;
            glGetError();

            glEnable(GL_FRAMEBUFFER_SRGB_EXT);
            err = glGetError();
            if (err == GL_NO_ERROR)
            {
                srgbEnabled = 1;
            }
            else
            {
                DBG("GlRenderContext: Unable to enable sRGB support: %1",
                        glErrorToString(err));
            }
            /*
            glGetIntegerv(GL_FRAMEBUFFER_SRGB_CAPABLE_EXT, &srgbEnabled);
            err = glGetError();
            if (false && err != GL_NO_ERROR)
            {
                DBG("GlRenderContext: failed to read sRGB status, disabling: %1",
                        glErrorToString(err));
                srgbEnabled = 0;
            }
            else
                srgbEnabled = 1;

            if (srgbEnabled)
            {
                glEnable(GL_FRAMEBUFFER_SRGB_EXT);
                DBG("GlRenderContext: sRGB surfaces enabled.");
            }
            */
        }
        else
        {
            DBG("GlRenderContext: No GL_ARB_framebuffer_sRGB support available.");
        }
#endif
        if (!srgbEnabled)
            DBG("GlRenderContext: sRGB surfaces disabled");

#ifdef GLX_EXT_swap_control
        //glXSwapIntervalEXT(dpy, glxWin_, 1);
        //glXSwapIntervalSGI(1);
#endif
    });
}

GlRenderState::~GlRenderState()
{
    // Queued behind every submit, so no fence can be added after it. The
    // idle poll captures this and must not outlive it. Unsignaled fences are
    // released here, off the render thread, as dropping one fails its
    // futures inline.
    std::vector<Fence> dropped;

    dispatcher_.dispatch([this, &dropped](Dispatched d, GlFunctions const& gl)
    {
        if (vertexArrayObject_)
        {
            gl.glDeleteVertexArrays(1, &vertexArrayObject_);
            vertexArrayObject_ = 0;
        }

        for (auto& fence : fences_)
        {
            if (fence.sync)
            {
                gl.glDeleteSync(fence.sync);
            }

            dropped.push_back(std::move(fence.fence));
        }

        fences_.clear();

        if (dispatcher_.hasIdleFunc(d))
            dispatcher_.unsetIdleFunc(d);
    });

    dispatcher_.wait();
}

void GlRenderState::submit(CommandBuffer&& commands)
{
    dispatcher_.dispatch([this, commands=std::move(commands)]
            (Dispatched d, GlFunctions const& gl) mutable
    {
        auto b = commands.begin();
        auto e = b;

        {
            ZoneScopedN("Sort commands");
            while (e != commands.end())
            {
                while (b != commands.end() && !std::holds_alternative<DrawCommand>(*b))
                    ++b;

                e = b;

                while (e != commands.end() && std::holds_alternative<DrawCommand>(*e))
                    ++e;

                std::sort(b, e, compareCommand);
                b = e;
            }
        }

        dispatchedRenderQueue(d, gl, std::move(commands));
    });
}

void GlRenderState::clear(Dispatched, GLbitfield mask)
{
    if (!enableDepthWrite_ && (mask & GL_DEPTH_BUFFER_BIT))
    {
        enableDepthWrite_ = true;
        glDepthMask(GL_TRUE);
    }

    glClear(mask);
}

void GlRenderState::setViewport(Dispatched, Vector2i size)
{
    if (viewportSize_ != size)
    {
        viewportSize_ = size;
        glViewport(0, 0, static_cast<GLsizei>(size[0]),
                static_cast<GLsizei>(size[1]));
    }
}

void GlRenderState::invalidateTextures(Dispatched)
{
    activeTextures_.clear();
}

void GlRenderState::dispatchedRenderQueue(Dispatched d, GlFunctions const& gl,
        CommandBuffer&& commands)
{
    ZoneScopedN("renderCommands");

    if (vertexArrayObject_ == 0)
    {
        gl.glGenVertexArrays(1, &vertexArrayObject_);
        gl.glBindVertexArray(vertexArrayObject_);
    }

    boundFramebuffer_ = nullptr;
    boundUniformSet_ = nullptr;
    for (auto i = commands.begin(); i != commands.end(); ++i)
    {
        RenderCommand& renderCommand = *i;

        if (std::holds_alternative<ClearCommand>(renderCommand))
        {
            ZoneScopedN("Clear command");

            ClearCommand const& clearCommand = std::get<ClearCommand>(renderCommand);

            GlBaseFramebuffer const& framebuffer = clearCommand.target.getImpl<
                GlBaseFramebuffer>();

            GLbitfield mask =
                (clearCommand.color ? GL_COLOR_BUFFER_BIT : 0)
                | (clearCommand.depth ? GL_DEPTH_BUFFER_BIT : 0)
                | (clearCommand.stencil ? GL_STENCIL_BUFFER_BIT : 0)
                ;

            if (boundFramebuffer_ != &framebuffer)
            {
                boundFramebuffer_ = &framebuffer;
                framebuffer.makeCurrent(d, dispatcher_, *this, gl);
            }

            glClearColor(clearCommand.r, clearCommand.g, clearCommand.b,
                    clearCommand.a);

            clear(d, mask);

            continue;
        }
        else if (std::holds_alternative<FenceCommand>(renderCommand))
        {
            ZoneScopedN("Fence command");
            auto&& fenceCommand = std::get<FenceCommand>(renderCommand);
            WaitingFence fence
            {
                gl.glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0),
                std::move(fenceCommand.fence)
            };

            fences_.push_back(std::move(fence));

            continue;
        }
        else if (std::holds_alternative<BufferUploadCommand>(renderCommand))
        {
            ZoneScopedN("Buffer upload command");
            auto&& uploadCommand = std::get<BufferUploadCommand>(renderCommand);

            if (std::holds_alternative<VertexBuffer>(uploadCommand.target))
            {
                auto&& buffer = std::get<VertexBuffer>(uploadCommand.target);
                auto&& glVertexBuffer = buffer.getImpl<GlVertexBuffer>();

                glVertexBuffer
                    .setData(d, gl, uploadCommand.data, uploadCommand.usage)
                    ;

                boundVbo_.reset();
            }
            else if (std::holds_alternative<IndexBuffer>(uploadCommand.target))
            {
                auto&& buffer = std::get<IndexBuffer>(uploadCommand.target);
                auto&& glIndexBuffer = buffer.getImpl<GlIndexBuffer>();

                glIndexBuffer
                    .setData(d, gl, uploadCommand.data, uploadCommand.usage)
                    ;

                boundIbo_.reset();
            }
            else if (std::holds_alternative<UniformBuffer>(uploadCommand.target))
            {
                auto&& buffer = std::get<UniformBuffer>(uploadCommand.target);
                auto&& glUniformBuffer = buffer.getImpl<GlUniformBuffer>();

                glUniformBuffer
                    .setData(d, gl, uploadCommand.data, uploadCommand.usage)
                    ;

                // The upload rebinds the generic uniform buffer target and can
                // outlive the deleted buffer's indexed bindings, so drop the
                // uniform-set cache; the next draw re-asserts its ranges.
                boundUniformSet_ = nullptr;
            }

            continue;
        }
        else if (auto* readback = std::get_if<ReadbackCommand>(&renderCommand))
        {
            ZoneScopedN("Readback command");

            GlBaseFramebuffer const& framebuffer = readback->source.getImpl<
                GlBaseFramebuffer>();

            if (!framebuffer.canReadback())
            {
                readback->promise.setFailure(std::make_exception_ptr(
                            ReadbackFailure(ReadbackError::Unsupported)));
                continue;
            }

            if (boundFramebuffer_ != &framebuffer)
            {
                boundFramebuffer_ = &framebuffer;
                framebuffer.makeCurrent(d, dispatcher_, *this, gl);
            }

            if (auto image = readPixels(framebuffer.getSize(d)))
            {
                readback->promise.set(std::move(*image));
            }
            else
            {
                readback->promise.setFailure(std::make_exception_ptr(
                            ReadbackFailure(ReadbackError::Failed)));
            }

            continue;
        }
        else if (std::holds_alternative<TextureUploadCommand>(renderCommand))
        {
            ZoneScopedN("Texture upload command");
            auto&& uploadCommand = std::get<TextureUploadCommand>(renderCommand);
            auto&& glTexture = uploadCommand.target.getImpl<GlTexture>();

            gl.glActiveTexture(GL_TEXTURE0);

            glTexture.setData(
                    d,
                    gl,
                    uploadCommand.size,
                    uploadCommand.format,
                    uploadCommand.data
                    );

            if (!activeTextures_.empty())
                activeTextures_[0] = glTexture.getGlObjectId();

            continue;
        }

        {
        ZoneScopedN("Draw command");
        assert(std::holds_alternative<DrawCommand>(renderCommand));

        DrawCommand const& command = std::get<DrawCommand>(renderCommand);

        GlPipeline const& pipeline = command.getPipeline().getImpl<GlPipeline>();
        Program const& program = pipeline.getProgram();
        GlProgram const& glProgram = program.getImpl<GlProgram>();
        auto& textures = command.getTextures();
        GlVertexBuffer const& vertexBuffer = command.getVertexBuffer()
            .getImpl<GlVertexBuffer>();
        GlBaseFramebuffer const& framebuffer = command.getFramebuffer().getImpl<
            GlBaseFramebuffer>();
        GlUniformSet const& uniformSet = command.getUniforms()
            .getImpl<GlUniformSet>();

        GLuint vbo = 0;
        GLuint ibo = 0;
        std::optional<btl::UniqueId> vboId;
        std::optional<btl::UniqueId> iboId;
        size_t count = 0;
        GLenum mode;

        if (boundFramebuffer_ != &framebuffer)
        {
            boundFramebuffer_ = &framebuffer;
            framebuffer.makeCurrent(d, dispatcher_, *this, gl);
        }

        vbo = vertexBuffer.getBuffer().getBuffer();
        vboId = vertexBuffer.getBuffer().getGlObjectId();
        mode = primitiveToGl(pipeline.getVertexSpec().getPrimitiveType());

        if (command.getIndexBuffer().has_value())
        {
            GlIndexBuffer const& ib = command.getIndexBuffer()
                ->getImpl<GlIndexBuffer>();

            ibo = ib.getBuffer().getBuffer();
            iboId = ib.getBuffer().getGlObjectId();
            count = ib.getCount();
        }
        else
            count = vertexBuffer.getSize() / pipeline.getVertexSpec().getStride();

        bool const depthWrite = !pipeline.isBlendEnabled();
        if (enableDepthWrite_ != depthWrite)
        {
            enableDepthWrite_ = depthWrite;
            glDepthMask(depthWrite ? GL_TRUE : GL_FALSE);
        }

        if (blendEnabled_ != pipeline.isBlendEnabled())
        {
            blendEnabled_ = pipeline.isBlendEnabled();
            if (blendEnabled_)
            {
                glEnable(GL_BLEND);
            }
            else
            {
                glDisable(GL_BLEND);
            }
        }

        if (blendEnabled_)
        {
            GLenum const src = blendModeToGl(pipeline.getSrcFactor());
            GLenum const dst = blendModeToGl(pipeline.getDstFactor());
            if (srcFactor_ != src || dstFactor_ != dst)
            {
                srcFactor_ = src;
                dstFactor_ = dst;
                glBlendFunc(srcFactor_, dstFactor_);
            }
        }

        // Set Textures
        std::size_t unit = 0;
        for (auto const& texture : textures)
        {
            GlTexture const& glTexture = texture.getImpl<GlTexture>();
            std::optional<btl::UniqueId> const texId =
                glTexture.getGlObjectId();

            if (unit == activeTextures_.size()
                    || activeTextures_[unit] != texId)
            {
                gl.glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
                glBindTexture(GL_TEXTURE_2D, glTexture.getGlObject());

                if (unit == activeTextures_.size())
                {
                    activeTextures_.push_back(texId);
                }
                else
                {
                    activeTextures_[unit] = texId;
                }
            }

            ++unit;
        }

        if (boundProgram_ != glProgram.getGlObjectId())
        {
            gl.glUseProgram(glProgram.getGlObject());
            boundProgram_ = glProgram.getGlObjectId();
        }

        if (boundVbo_ != vboId)
        {
            gl.glBindBuffer(GL_ARRAY_BUFFER, vbo);

            if (vbo)
            {
                pushSpec(d, gl, pipeline.getVertexSpec(),
                        activeAttribs_);
            }

            boundVbo_ = vboId;
        }

        if (boundIbo_ != iboId)
        {
            gl.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
            boundIbo_ = iboId;
        }

        if (boundUniformSet_ != &uniformSet)
        {
            boundUniformSet_ = &uniformSet;

            for (auto const& uniformRange : uniformSet)
            {
                size_t binding = uniformRange.first;
                UniformBufferRange const& range = uniformRange.second;
                GlUniformBuffer const& uniformBuffer = range.buffer.getImpl<
                    GlUniformBuffer>();

                gl.glBindBufferRange(GL_UNIFORM_BUFFER,
                        static_cast<GLuint>(binding),
                        uniformBuffer.getBuffer().getBuffer(),
                        static_cast<GLintptr>(range.offset),
                        static_cast<GLsizeiptr>(range.size)
                        );
            }
        }

        if (ibo)
        {
            ZoneScopedN("glDrawElement");
            glDrawElements(mode, static_cast<GLsizei>(count),
                    GL_UNSIGNED_INT, 0);
        }
        else
        {
            ZoneScopedN("glDrawArarys");
            glDrawArrays(mode, 0, static_cast<GLsizei>(count));
        }
        }
    }

    {
        ZoneScopedN("glFlush");
        glFlush();
    }

    checkFences(d, gl);
}

void GlRenderState::checkFences(Dispatched d, GlFunctions const& gl)
{
    ZoneScoped;

    std::vector<btl::future::Promise<>> signaled;

    auto i = fences_.begin();
    while (i != fences_.end())
    {
        auto&& fence = *i;

        // A sync that failed to create or to wait on would never signal, so
        // it is treated as signaled rather than hold its frame slot forever.
        GLenum err = fence.sync
            ? gl.glClientWaitSync(fence.sync, 0, 0)
            : GL_WAIT_FAILED;
        switch(err)
        {
        case GL_ALREADY_SIGNALED:
        case GL_CONDITION_SATISFIED:
        case GL_WAIT_FAILED:
            fence.fence.getImpl<BasicFence>().signal(signaled);

            if (fence.sync)
            {
                gl.glDeleteSync(fence.sync);
            }

            i = fences_.erase(i);
            break;

        default:
            ++i;
        }
    }

    // Never fulfil here: this runs on the render thread, and in the idle
    // poll under the dispatcher's mutex.
    drain_->post(std::move(signaled));

    if (!fences_.empty() && !dispatcher_.hasIdleFunc(d))
    {
        dispatcher_.setIdleFunc(d, std::chrono::duration<float>(0.016f),
                [this](Dispatched idle, GlFunctions const& gl)
                {
                    checkFences(idle, gl);
                });
    }
    else if (fences_.empty() && dispatcher_.hasIdleFunc(d))
    {
        dispatcher_.unsetIdleFunc(d);
    }
}

void GlRenderState::pushSpec(Dispatched, GlFunctions const& gl,
        VertexSpec const& vertexSpec, std::vector<GLint>& activeAttribs)
{
    ZoneScoped;

    size_t stride = vertexSpec.getStride();
    std::vector<VertexSpec::Spec> const& specs = vertexSpec.getSpecs();
    std::vector<GLint> attribs;
    attribs.reserve(specs.size());

    for (auto i = specs.begin(); i != specs.end(); ++i)
    {
        VertexSpec::Spec const& spec = *i;

        attribs.push_back(spec.attribLoc);
        gl.glVertexAttribPointer(spec.attribLoc, static_cast<GLint>(spec.size),
                typeToGl(spec.type), spec.normalized,
                static_cast<GLsizei>(stride), (void*)spec.pointer);

        /*DBG("attrib: %1 %2 %3 %4 %5 %6", spec.attribLoc, spec.size,
                glTypeToString(typeToGl(spec.type)), spec.normalized,
                stride, spec.pointer);*/
    }

    std::sort(attribs.begin(), attribs.end());

    auto j = activeAttribs.begin();

    for (auto i = attribs.begin(); i != attribs.end(); ++i)
    {
        while (j != activeAttribs.end() && *j < *i)
        {
            gl.glDisableVertexAttribArray(*j);
            ++j;
        }

        if (j == activeAttribs.end() || *i < *j)
            gl.glEnableVertexAttribArray(*i);

        if (j != activeAttribs.end())
            ++j;
    }
    activeAttribs.swap(attribs);
}

} // namespace ase

