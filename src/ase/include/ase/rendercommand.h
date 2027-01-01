#pragma once

#include "window.h"
#include "drawcommand.h"
#include "readback.h"
#include "scissorrect.h"

#include <btl/future/promise.h>
#include "fence.h"

#include <optional>
#include <variant>

namespace ase
{
    struct ClearCommand
    {
        Framebuffer target;
        float r = 0.0f;
        float g = 0.0f;
        float b = 0.0f;
        float a = 1.0f;
        bool color = true;
        bool depth = true;
        bool stencil = true;
        std::optional<ScissorRect> scissor;
    };

    struct FenceCommand
    {
        Fence fence;
    };

    /**
     * @brief Ends the run of draws before it; otherwise does nothing.
     *
     * Draws between two non-draw commands may be reordered against each
     * other. A barrier separates draws that must stay in order, such as
     * a draw into a texture and a later draw that samples it.
     */
    struct BarrierCommand
    {
    };

    struct BufferUploadCommand
    {
        std::variant<VertexBuffer, IndexBuffer, UniformBuffer> target;
        Buffer data;
        Usage usage;
    };

    struct TextureUploadCommand
    {
        Texture target;
        Buffer data;
        Vector2i size;
        Format format;
    };

    struct ReadbackCommand
    {
        Framebuffer source;
        btl::future::Promise<ReadbackImage> promise;
    };

    struct TextureSubUploadCommand
    {
        Texture target;
        Buffer data;
        Vector2i offset;
        Vector2i size;
    };

    using RenderCommand = std::variant<
        DrawCommand,
        ClearCommand,
        FenceCommand,
        BarrierCommand,
        BufferUploadCommand,
        TextureUploadCommand,
        ReadbackCommand,
        TextureSubUploadCommand
        >;

} // namespace ase
