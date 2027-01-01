#include "glrenderstate.h"

#include "glusage.h"
#include "gluniformbuffer.h"
#include "gluniformset.h"
#include "glprogram.h"
#include "glvertexbuffer.h"
#include "glindexbuffer.h"
#include "gltexture.h"
#include "glerror.h"
#include "gltype.h"
#include "glblendmode.h"
#include "glpipeline.h"
#include "glrenderbuffer.h"
#include "glbaseframebuffer.h"
#include "glformat.h"
#include "gldispatchedcontext.h"
#include "glrendercontext.h"
#include "drawsort.h"

#include "basicfence.h"
#include "rendercommand.h"
#include "commandbuffer.h"
#include "framebufferimpl.h"
#include "texture.h"
#include "renderbuffer.h"

#include "debug.h"

#include "systemgl.h"

#include <btl/async.h>

#include <tracy/Tracy.hpp>

#include <algorithm>
#include <cassert>
#include <exception>
#include <limits>
#include <optional>
#include <variant>
#include <vector>

namespace ase
{

namespace
{
    // Depth settles these among themselves, so they keep their submission
    // order; every other draw in a run is drawn back to front by z, as
    // blended draws are.
    bool drawsInAnyOrder(GlPipeline const& pipeline)
    {
        return !pipeline.isBlendEnabled()
            && pipeline.isDepthTestEnabled()
            && pipeline.isDepthWriteEnabled();
    }

    DrawKey drawKey(RenderCommand const& command)
    {
        DrawCommand const& draw = std::get<DrawCommand>(command);
        return DrawKey{
                &draw.getFramebuffer().getImpl<FramebufferImpl>(),
                !drawsInAnyOrder(draw.getPipeline().getImpl<GlPipeline>()),
                draw.getZ()
                };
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
    dispatcher_.dispatch([](Dispatched, GlFunctions const&)
    {
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_FRAMEBUFFER_SRGB);

        // Texture rows are uploaded tightly packed; the GL default of 4
        // would pad rows of 1- and 3-byte pixels.
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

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
        framebufferObjects_.clear([&](GlFramebufferObject const& object)
            {
                deleteFramebufferObject(d, gl, object);
            });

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

        idlePeriod_.reset();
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
        {
            CommandBuffer executed = std::move(commands);

            {
                ZoneScopedN("Sort commands");
                sortDrawRuns(executed.begin(), executed.end(),
                        [](auto begin, auto end)
                        {
                            sortDraws(begin, end, drawKey);
                        });
            }

            dispatchedRenderQueue(d, gl, std::move(executed));
        }

        sweepFramebufferObjects(d, gl);
        updateIdle(d);
    });
}

void GlRenderState::clear(Dispatched, GLbitfield mask)
{
    if (!depthWrite_ && (mask & GL_DEPTH_BUFFER_BIT))
    {
        depthWrite_ = true;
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

void GlRenderState::bindFramebuffer(Dispatched, GlFunctions const& gl,
        GLuint framebuffer)
{
    if (boundFramebufferObject_ != framebuffer)
    {
        boundFramebufferObject_ = framebuffer;
        gl.glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    }
}

void GlRenderState::setScissor(Dispatched,
        std::optional<ScissorRect> const& scissor)
{
    if (scissor_ == scissor)
        return;

    if (scissor.has_value() != scissor_.has_value())
    {
        if (scissor)
            glEnable(GL_SCISSOR_TEST);
        else
            glDisable(GL_SCISSOR_TEST);
    }

    if (scissor)
        glScissor(scissor->x, scissor->y, scissor->width, scissor->height);

    scissor_ = scissor;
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

    // A framebuffer freed since the last submit may reuse a bound one's
    // address.
    boundFramebuffer_ = nullptr;
    boundUniformSet_ = nullptr;
    boundFramebufferObject_ = std::nullopt;
    for (auto i = commands.begin(); i != commands.end(); ++i)
    {
        RenderCommand& renderCommand = *i;

        if (std::holds_alternative<ClearCommand>(renderCommand))
        {
            ZoneScopedN("Clear command");

            ClearCommand const& clearCommand = std::get<ClearCommand>(renderCommand);

            GLbitfield mask =
                (clearCommand.color ? GL_COLOR_BUFFER_BIT : 0)
                | (clearCommand.depth ? GL_DEPTH_BUFFER_BIT : 0)
                | (clearCommand.stencil ? GL_STENCIL_BUFFER_BIT : 0)
                ;

            bindTarget(d, gl, clearCommand.target.getImpl<FramebufferImpl>());

            setScissor(d, clearCommand.scissor);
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
        else if (std::holds_alternative<BarrierCommand>(renderCommand))
        {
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

            FramebufferImpl const& framebuffer = readback->source.getImpl<
                FramebufferImpl>();
            AttachmentFramebuffer const* attachments =
                framebuffer.asAttachments();
            GlBaseFramebuffer const* window = attachments
                ? nullptr
                : &static_cast<GlBaseFramebuffer const&>(framebuffer);

            if (window && !window->canReadback())
            {
                readback->promise.setFailure(std::make_exception_ptr(
                            ReadbackFailure(ReadbackError::Unsupported)));
                continue;
            }

            bindTarget(d, gl, framebuffer);

            Vector2i const size = window
                ? window->getSize(d)
                : attachments->snapshot().attachments.size;

            if (auto image = readPixels(size))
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
        else if (std::holds_alternative<TextureSubUploadCommand>(renderCommand))
        {
            ZoneScopedN("Texture sub upload command");
            auto&& uploadCommand =
                std::get<TextureSubUploadCommand>(renderCommand);
            auto&& glTexture = uploadCommand.target.getImpl<GlTexture>();

            gl.glActiveTexture(GL_TEXTURE0);

            glTexture.setSubData(
                    d,
                    gl,
                    uploadCommand.offset,
                    uploadCommand.size,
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
        GlUniformSet const& uniformSet = command.getUniforms()
            .getImpl<GlUniformSet>();

        GLuint vbo = 0;
        GLuint ibo = 0;
        std::optional<btl::UniqueId> vboId;
        std::optional<btl::UniqueId> iboId;
        size_t count = 0;
        GLenum mode;

        assert(command.getPipeline().matchesTarget(command.getFramebuffer()));

        bindTarget(d, gl, command.getFramebuffer().getImpl<FramebufferImpl>());

        setScissor(d, command.getScissor());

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

        if (depthTest_ != pipeline.isDepthTestEnabled())
        {
            depthTest_ = pipeline.isDepthTestEnabled();
            if (depthTest_)
            {
                glEnable(GL_DEPTH_TEST);
            }
            else
            {
                glDisable(GL_DEPTH_TEST);
            }
        }

        if (depthWrite_ != pipeline.isDepthWriteEnabled())
        {
            depthWrite_ = pipeline.isDepthWriteEnabled();
            glDepthMask(depthWrite_ ? GL_TRUE : GL_FALSE);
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

        if (cullMode_ != pipeline.getCullMode())
        {
            cullMode_ = pipeline.getCullMode();
            if (cullMode_ == CullMode::Off)
            {
                glDisable(GL_CULL_FACE);
            }
            else
            {
                glEnable(GL_CULL_FACE);
                glCullFace(cullMode_ == CullMode::Back ? GL_BACK : GL_FRONT);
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

        if (boundUniformSet_ != &uniformSet
                || boundUniformSetVersion_ != uniformSet.getVersion())
        {
            boundUniformSet_ = &uniformSet;
            boundUniformSetVersion_ = uniformSet.getVersion();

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

        uint32_t const instances = command.getInstanceCount();
        assert(instances <= (std::numeric_limits<GLsizei>::max)());
        if (ibo && instances == 1)
        {
            ZoneScopedN("glDrawElement");
            glDrawElements(mode, static_cast<GLsizei>(count),
                    GL_UNSIGNED_INT, 0);
        }
        else if (ibo)
        {
            ZoneScopedN("glDrawElementsInstanced");
            gl.glDrawElementsInstanced(
                    mode,
                    static_cast<GLsizei>(count),
                    GL_UNSIGNED_INT,
                    0,
                    static_cast<GLsizei>(instances));
        }
        else if (instances == 1)
        {
            ZoneScopedN("glDrawArarys");
            glDrawArrays(mode, 0, static_cast<GLsizei>(count));
        }
        else
        {
            ZoneScopedN("glDrawArraysInstanced");
            gl.glDrawArraysInstanced(
                    mode,
                    0,
                    static_cast<GLsizei>(count),
                    static_cast<GLsizei>(instances));
        }
        }
    }

    {
        ZoneScopedN("glFlush");
        glFlush();
    }

    checkFences(d, gl);
}

void GlRenderState::checkFences(Dispatched, GlFunctions const& gl)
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
}

void GlRenderState::bindTarget(Dispatched d, GlFunctions const& gl,
        FramebufferImpl const& framebuffer)
{
    AttachmentFramebuffer const* attachments = framebuffer.asAttachments();
    if (!attachments)
    {
        if (boundFramebuffer_ != &framebuffer)
        {
            boundFramebuffer_ = &framebuffer;
            static_cast<GlBaseFramebuffer const&>(framebuffer).makeCurrent(d,
                    dispatcher_, *this, gl);
        }
        return;
    }

    uint64_t const generation = attachments->getGeneration();
    if (boundFramebuffer_ == &framebuffer
            && boundFramebufferGeneration_ == generation)
    {
        return;
    }

    GlFramebufferObject const object = framebufferObjects_.get(*attachments,
            [&](AttachmentFramebuffer::Snapshot const& snapshot)
            {
                return createFramebufferObject(d, gl, snapshot.attachments);
            },
            [&](GlFramebufferObject const& old)
            {
                deleteFramebufferObject(d, gl, old);
            });

    bindFramebuffer(d, gl, object.name);
    setViewport(d, object.size);
    boundFramebuffer_ = &framebuffer;
    boundFramebufferGeneration_ = generation;
}

GlRenderState::GlFramebufferObject GlRenderState::createFramebufferObject(
        Dispatched d, GlFunctions const& gl,
        AttachmentFramebuffer::Attachments const& attachments)
{
    GlFramebufferObject object{ 0, attachments.size };
    gl.glGenFramebuffers(1, &object.name);
    bindFramebuffer(d, gl, object.name);

    GLenum index = 0;
    for (std::optional<Texture> const& target : attachments.color)
    {
        if (target.has_value())
        {
            GlTexture& texture = const_cast<GlTexture&>(
                    target->getImpl<GlTexture>());
            texture.allocate(d, gl);

            gl.glFramebufferTexture2D(GL_FRAMEBUFFER,
                    GL_COLOR_ATTACHMENT0 + index, GL_TEXTURE_2D,
                    texture.getGlObject(), 0);
        }

        ++index;
    }

    // allocate() binds on whichever texture unit is active.
    invalidateTextures(d);

    if (attachments.depth.has_value())
    {
        GlRenderbuffer& depth = const_cast<GlRenderbuffer&>(
                attachments.depth->getImpl<GlRenderbuffer>());
        depth.makeCurrent(d, gl);

        gl.glFramebufferRenderbuffer(GL_FRAMEBUFFER,
                formatToGlDepthAttachment(depth.getFormat()),
                GL_RENDERBUFFER, depth.getGlObject());
    }

    return object;
}

void GlRenderState::deleteFramebufferObject(Dispatched, GlFunctions const& gl,
        GlFramebufferObject const& object)
{
    gl.glDeleteFramebuffers(1, &object.name);

    // Deleting the bound object binds 0.
    if (boundFramebufferObject_ == object.name)
    {
        boundFramebufferObject_ = std::nullopt;
        boundFramebuffer_ = nullptr;
    }
}

void GlRenderState::sweepFramebufferObjects(Dispatched d,
        GlFunctions const& gl)
{
    framebufferObjects_.sweep([&](GlFramebufferObject const& object)
        {
            deleteFramebufferObject(d, gl, object);
        });
}

void GlRenderState::onIdle(Dispatched d, GlFunctions const& gl)
{
    checkFences(d, gl);
    sweepFramebufferObjects(d, gl);
    updateIdle(d);
}

void GlRenderState::updateIdle(Dispatched d)
{
    std::optional<std::chrono::milliseconds> period;
    if (!fences_.empty())
        period = std::chrono::milliseconds(16);
    else if (!framebufferObjects_.empty())
        period = std::chrono::seconds(1);

    if (period == idlePeriod_)
        return;

    idlePeriod_ = period;
    if (period)
    {
        dispatcher_.setIdleFunc(d,
                *period,
                [this](Dispatched idle, GlFunctions const& gl)
                {
                    onIdle(idle, gl);
                });
    }
    else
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

