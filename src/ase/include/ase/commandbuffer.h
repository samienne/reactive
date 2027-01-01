#pragma once

#include "rendercommand.h"
#include "readback.h"
#include "asevisibility.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

namespace ase
{
    class ASE_EXPORT CommandBuffer
    {
    public:
        using Iterator = std::vector<RenderCommand>::iterator;
        using ConstIterator = std::vector<RenderCommand>::const_iterator;

        /**
         * @brief Draw `instanceCount` instances of a mesh, limited to
         * `scissor` when one is given.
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
                uint32_t instanceCount = 1,
                std::optional<ScissorRect> scissor = std::nullopt);

        /**
         * @brief Clear the chosen buffers of `target`, limited to `scissor`
         * when one is given.
         */
        void pushClear(Framebuffer target,
                float r = 0.0f,
                float g = 0.0f,
                float b = 0.0f,
                float a = 1.0f,
                bool color = true,
                bool depth = true,
                bool stencil = false,
                std::optional<ScissorRect> scissor = std::nullopt
                );

        /**
         * @brief A fence that signals once the commands pushed before it
         * complete.
         */
        Fence pushFence();

        /**
         * @brief Keep the draws pushed so far ahead of those pushed next.
         *
         * Draws are otherwise free to be reordered up to the next
         * non-draw command.
         */
        void pushBarrier();

        void pushUpload(
                std::variant<VertexBuffer, IndexBuffer, UniformBuffer> target,
                Buffer data,
                Usage usage
                );

        /**
         * @brief Upload `data` as the whole of `target`.
         *
         * `data` holds `size` tightly packed pixels in `format`, which
         * must be the size and format `target` was made with: a texture
         * never changes either after `makeTexture`.
         */
        void pushUpload(Texture target, Buffer data, Vector2i size,
                Format format);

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

    /**
     * @brief Calls `sortRun(begin, end)` on each run of consecutive
     * depth-tested draws.
     *
     * Every other command in [first, last) keeps its place and ends the run
     * before it: a draw whose pipeline does not test depth as well as a
     * clear, an upload, a fence or a barrier.
     */
    template <class Iterator, class SortRun>
    void sortDrawRuns(Iterator first, Iterator last, SortRun sortRun)
    {
        auto isSortable = [](RenderCommand const& command)
        {
            auto const* draw = std::get_if<DrawCommand>(&command);
            return draw && draw->getPipeline().isDepthTestEnabled();
        };

        while (first != last)
        {
            first = std::find_if(first, last, isSortable);
            auto runEnd = std::find_if_not(first, last, isSortable);
            sortRun(first, runEnd);
            first = runEnd;
        }
    }
} // namespace ase


