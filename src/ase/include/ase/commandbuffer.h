#pragma once

#include "rendercommand.h"
#include "readback.h"
#include "asevisibility.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace ase
{
    class ASE_EXPORT CommandBuffer
    {
    public:
        using Iterator = std::vector<RenderCommand>::iterator;
        using ConstIterator = std::vector<RenderCommand>::const_iterator;

        /**
         * @brief Draw `instanceCount` instances of a mesh.
         *
         * An `instanceCount` of 0 draws nothing. There are no per-instance
         * vertex attributes: instances differ only through the
         * shader's instance index.
         */
        void push(
                Framebuffer framebuffer,
                Pipeline pipeline,
                UniformSet uniforms,
                VertexBuffer vertexBuffer,
                std::optional<IndexBuffer> indexBuffer,
                std::vector<Texture> textures,
                float z,
                uint32_t instanceCount = 1);

        void pushClear(Framebuffer target,
                float r = 0.0f,
                float g = 0.0f,
                float b = 0.0f,
                float a = 1.0f,
                bool color = true,
                bool depth = true,
                bool stencil = false
                );

        /**
         * @brief A fence that signals once the commands pushed before it
         * complete.
         */
        Fence pushFence();

        void pushUpload(
                std::variant<VertexBuffer, IndexBuffer, UniformBuffer> target,
                Buffer data,
                Usage usage
                );

        void pushUpload(Texture target, Buffer data, Vector2i size, Format format);

        /**
         * @brief Read back the whole colour of `source` once the commands
         * pushed before it have drawn.
         *
         * The size is the framebuffer's when the command runs, and the image
         * carries it. The future completes on any thread with the pixels, or
         * fails with `ReadbackFailure`: `ReadbackError::Unsupported` when
         * the render context's `canReadback()` is false or the backend
         * cannot read this framebuffer, or `ReadbackError::Failed` when the
         * read itself fails. It fails with
         * `btl::future::BrokenPromise` if the command is dropped unrun, as
         * when the render context is destroyed first.
         */
        btl::future::Future<ReadbackImage> pushReadback(Framebuffer source);

        /**
         * @brief Upload `data` into the `size` region of `target` at `offset`.
         *
         * `data` holds `size` tightly packed pixels in the texture's format.
         * The region must lie inside the texture; its size and format do not
         * change, so a texture may be filled piecewise after `makeTexture`.
         */
        void pushSubUpload(
                Texture target,
                Buffer data,
                Vector2i offset,
                Vector2i size);

        size_t size() const;
        Iterator begin();
        Iterator end();

        ConstIterator begin() const;
        ConstIterator end() const;

    private:
        std::vector<RenderCommand> commands_;
    };
} // namespace ase


