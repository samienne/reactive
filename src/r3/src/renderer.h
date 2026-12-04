#pragma once

#include "ownedcache.h"

#include "r3/drawlist.h"
#include "r3/pass.h"
#include "r3/view.h"

#include <ase/commandbuffer.h>
#include <ase/framebuffer.h>
#include <ase/indexbuffer.h>
#include <ase/pipeline.h>
#include <ase/program.h>
#include <ase/uniformbuffer.h>
#include <ase/uniformset.h>
#include <ase/vertexbuffer.h>

#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace ase
{
    class RenderContext;
}

namespace r3
{
    class Renderer
    {
    public:
        void draw(
                ase::RenderContext& context,
                ase::CommandBuffer& commands,
                ase::Framebuffer const& target,
                View const& view,
                Environment const& environment,
                DrawList const& list);

        void release();

    private:
        struct MeshBuffers
        {
            ase::VertexBuffer vertices;
            std::optional<ase::IndexBuffer> indices;
        };

        MeshBuffers const& getMesh(
                ase::RenderContext& context,
                ase::CommandBuffer& commands,
                std::shared_ptr<Mesh const> const& mesh);

        ase::Pipeline const& getPipeline(
                ase::RenderContext& context,
                std::shared_ptr<Material const> const& material,
                std::shared_ptr<Mesh const> const& mesh);

        ase::UniformSet const& getUniformSet(
                ase::RenderContext& context,
                size_t offset);

        void evictUnused();

        OwnedCache<Mesh, MeshBuffers> meshes_;
        OwnedCache<Material, ase::Program> programs_;
        std::map<std::pair<Material const*, Mesh const*>, ase::Pipeline>
            pipelines_;
        std::optional<ase::UniformBuffer> frameUniforms_;
        std::optional<ase::UniformBuffer> itemUniforms_;
        std::vector<ase::UniformSet> uniformSets_;
    };
} // namespace r3
