#pragma once

#include "drawsort.h"

#include "commandbuffer.h"
#include "cullmode.h"
#include "fence.h"
#include "vector.h"

#include "asevisibility.h"

#include "systemgl.h"

#include <btl/uniqueid.h>

#include <memory>
#include <optional>
#include <vector>

namespace ase
{
    class GlRenderContext;
    class VertexSpec;
    class UniformBuffer;
    class FramebufferImpl;
    class GlDispatchedContext;
    class GlBaseFramebuffer;
    class GlUniformSet;
    class FenceDrain;
    struct GlFunctions;
    struct Dispatched;

    class ASE_EXPORT GlRenderState
    {
    public:
        GlRenderState(GlDispatchedContext& dispatcher);
        ~GlRenderState();

        void submit(CommandBuffer&& commands);
        void clear(Dispatched, GLbitfield mask);
        void setViewport(Dispatched, Vector2i size);
        void invalidateTextures(Dispatched);

    private:
        void sortDraws(
                CommandBuffer::Iterator begin,
                CommandBuffer::Iterator end);

        // These functions need to be called in dispatched context.
        void pushSpec(Dispatched, GlFunctions const& gl, VertexSpec const& spec,
                std::vector<int>& activeAttribs);
        void dispatchedRenderQueue(Dispatched, GlFunctions const& gl,
                CommandBuffer&& commands);
        void checkFences(Dispatched, GlFunctions const& gl);

    private:
        GlDispatchedContext& dispatcher_;

        // Active sync objects
        struct WaitingFence
        {
            GLsync sync;
            Fence fence;
        };

        std::vector<WaitingFence> fences_;

        // Fulfils the signaled fences' futures off the render thread.
        std::shared_ptr<FenceDrain> drain_;

        // Current state
        Vector2i viewportSize_ = Vector2i(0, 0);
        GlBaseFramebuffer const* boundFramebuffer_ = nullptr;
        GLuint vertexArrayObject_ = 0;
        std::optional<btl::UniqueId> boundProgram_;
        std::optional<btl::UniqueId> boundVbo_;
        std::optional<btl::UniqueId> boundIbo_;
        GLenum srcFactor_ = GL_ONE;
        GLenum dstFactor_ = GL_ZERO;
        GlUniformSet const* boundUniformSet_ = nullptr;
        std::vector<GLint> activeAttribs_;
        std::vector<std::optional<btl::UniqueId>> activeTextures_;
        DrawSort drawSort_;
        std::vector<DrawKey> drawKeys_;
        std::vector<RenderCommand> sortedDraws_;

        bool enableDepthWrite_ = true;
        bool blendEnabled_ = false;
        CullMode cullMode_ = CullMode::None;
    };
} // namespace ase

