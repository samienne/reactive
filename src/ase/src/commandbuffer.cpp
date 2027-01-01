#include "commandbuffer.h"

#include "basicfence.h"
#include "rendercommand.h"
#include "textureimpl.h"

#include <cassert>
#include <iostream>

namespace ase
{

void CommandBuffer::push(
        Framebuffer framebuffer,
        Pipeline pipeline,
        UniformSet uniforms,
        VertexBuffer vertexBuffer,
        std::optional<IndexBuffer> indexBuffer,
        std::vector<Texture> textures,
        float z,
        uint32_t instanceCount,
        std::optional<ScissorRect> scissor)
{
    commands_.push_back(DrawCommand(
                std::move(framebuffer),
                std::move(pipeline),
                std::move(uniforms),
                std::move(vertexBuffer),
                std::move(indexBuffer),
                std::move(textures),
                z,
                instanceCount,
                scissor
                ));
}

void CommandBuffer::pushClear(Framebuffer target,
        float r,
        float g,
        float b,
        float a,
        bool color,
        bool depth,
        bool stencil,
        std::optional<ScissorRect> scissor
        )
{
    commands_.push_back(ClearCommand{
            std::move(target),
            r, g, b, a, color, depth, stencil, scissor
            });
}

Fence CommandBuffer::pushFence()
{
    Fence fence(std::make_shared<BasicFence>());

    commands_.push_back(FenceCommand{ fence });

    return fence;
}

void CommandBuffer::pushBarrier()
{
    commands_.push_back(BarrierCommand{});
}

void CommandBuffer::pushUpload(
        std::variant<VertexBuffer, IndexBuffer, UniformBuffer> target,
        Buffer data,
        Usage usage
        )
{
    commands_.push_back(BufferUploadCommand
            {
                std::move(target),
                std::move(data),
                usage
            });
}

void CommandBuffer::pushUpload(Texture target, Buffer data, Vector2i size, Format format)
{
    target.getImpl<TextureImpl>().setSize(size);
    target.getImpl<TextureImpl>().setFormat(format);

    commands_.push_back(TextureUploadCommand
            {
                std::move(target),
                std::move(data),
                size,
                format
            });
}

btl::future::Future<ReadbackImage> CommandBuffer::pushReadback(
        Framebuffer source)
{
    auto control =
        std::make_shared<btl::future::FutureControl<ReadbackImage>>();

    commands_.push_back(ReadbackCommand
            {
                std::move(source),
                { control }
            });

    return { std::move(control) };
}

void CommandBuffer::pushSubUpload(
        Texture target,
        Buffer data,
        Vector2i offset,
        Vector2i size)
{
    assert(offset[0] >= 0 && offset[1] >= 0);
    assert(size[0] >= 0 && size[1] >= 0);
    assert(offset[0] + size[0] <= target.getSize()[0]);
    assert(offset[1] + size[1] <= target.getSize()[1]);

    commands_.push_back(TextureSubUploadCommand
            {
                std::move(target),
                std::move(data),
                offset,
                size
            });
}

size_t CommandBuffer::size() const
{
    return commands_.size();
}

CommandBuffer::Iterator CommandBuffer::begin()
{
    return commands_.begin();
}

CommandBuffer::Iterator CommandBuffer::end()
{
    return commands_.end();
}

CommandBuffer::ConstIterator CommandBuffer::begin() const
{
    return commands_.begin();
}

CommandBuffer::ConstIterator CommandBuffer::end() const
{
    return commands_.end();
}

} // namespace ase


