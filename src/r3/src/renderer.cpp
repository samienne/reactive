#include "renderer.h"

#include "batching.h"

#include <ase/buffer.h>
#include <ase/fragmentshader.h>
#include <ase/namedvertexspec.h>
#include <ase/rendercontext.h>
#include <ase/uniformbufferrange.h>
#include <ase/usage.h>
#include <ase/vertexshader.h>
#include <ase/vertexspec.h>

#include <algorithm>
#include <cstdint>
#include <string>

namespace r3
{

namespace
{
    char const* const prelude =
        "#version 330\n"
        "#extension GL_ARB_shading_language_420pack : require\n"
        "layout(std140, binding = 0) uniform Frame\n"
        "{\n"
        "    mat4 viewProjection;\n"
        "    vec4 eye;\n"
        "    vec4 lightDirection;\n"
        "    vec4 lightColor;\n"
        "    vec4 ambient;\n"
        "    vec4 fog;\n"
        "} frame;\n"
        "struct R3Item\n"
        "{\n"
        "    mat4 model;\n"
        "    mat4 normalMatrix;\n"
        "    vec4 color;\n"
        "    vec4 params;\n"
        "};\n"
        "layout(std140, binding = 1) uniform Items\n"
        "{\n"
        "    R3Item r3Items[96];\n"
        "};\n"
        "vec3 applyFog(vec3 color, float distance)\n"
        "{\n"
        "    float f = smoothstep(0.25, 1.0, distance / frame.fog.w);\n"
        "    return mix(color, frame.fog.rgb, f);\n"
        "}\n";

    char const* const vertexPrefix = "#define item r3Items[gl_InstanceID]\n";

    char const* const vertexSuffix =
        "flat out int r3Instance;\n"
        "void main()\n"
        "{\n"
        "    r3Instance = gl_InstanceID;\n"
        "    vertexMain();\n"
        "}\n";

    char const* const fragmentPrefix =
        "flat in int r3Instance;\n"
        "#define item r3Items[r3Instance]\n";

    size_t const frameFloats = 16 + 5 * 4;
    size_t const itemFloats = 2 * 16 + 2 * 4;

    // The array length in the prelude; 96 items of 160 bytes stay under
    // the 16384-byte block size GL 3.3 guarantees.
    size_t const maxInstances = 96;
    size_t const blockBytes = maxInstances * itemFloats * sizeof(float);

    // Uniform buffer offsets must be multiples of
    // GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, which is at most 256 on every
    // known implementation; GL sets no upper bound and it is not queried.
    size_t const offsetAlignment = 256;

    void appendVec4(
            std::vector<float>& data,
            ase::Vector3f const& v,
            float w)
    {
        data.insert(data.end(), { v.x(), v.y(), v.z(), w });
    }

    template <class Map, class Predicate>
    void eraseIf(Map& map, Predicate predicate)
    {
        for (auto i = map.begin(); i != map.end();)
        {
            if (predicate(*i))
            {
                i = map.erase(i);
            }
            else
            {
                ++i;
            }
        }
    }

    void writeMatrix(float* out, ase::Matrix4f const& m)
    {
        std::copy_n(m.data(), 16, out);
    }

    std::vector<float> frameBlock(
            View const& view,
            Environment const& environment)
    {
        ase::Matrix4f const viewProjection = view.projection * view.view;

        std::vector<float> data(
                viewProjection.data(),
                viewProjection.data() + 16);
        appendVec4(data, view.eye, 1.0f);
        appendVec4(data, environment.lightDirection.normalized(), 0.0f);
        appendVec4(data, environment.lightColor, 0.0f);
        appendVec4(data, environment.ambient, 0.0f);
        appendVec4(data, environment.background, environment.fogDistance);
        return data;
    }

    // The cofactor matrix is the inverse transpose up to a positive scale,
    // which the shader normalises away, and stays defined when the model
    // flattens an axis to zero.
    ase::Matrix4f normalMatrix(ase::Matrix4f const& model)
    {
        ase::Matrix3f const m = model.topLeftCorner<3, 3>();
        ase::Vector3f const a = m.col(0);
        ase::Vector3f const b = m.col(1);
        ase::Vector3f const c = m.col(2);
        float const sign = a.dot(b.cross(c)) < 0.0f ? -1.0f : 1.0f;

        ase::Matrix4f normal = ase::Matrix4f::Identity();
        normal.block<3, 1>(0, 0) = sign * b.cross(c);
        normal.block<3, 1>(0, 1) = sign * c.cross(a);
        normal.block<3, 1>(0, 2) = sign * a.cross(b);
        return normal;
    }

    std::vector<size_t> chunkOffsets(std::vector<Chunk> const& chunks)
    {
        std::vector<size_t> offsets;
        size_t offset = 0;
        for (Chunk const& chunk : chunks)
        {
            offsets.push_back(offset);
            size_t const end = offset
                + chunk.items.size() * itemFloats * sizeof(float);
            offset = (end + offsetAlignment - 1)
                / offsetAlignment * offsetAlignment;
        }
        return offsets;
    }

    // Every chunk binds a whole block, so the data runs a block past the
    // last chunk's offset.
    std::vector<float> itemBlocks(
            DrawList const& list,
            std::vector<Chunk> const& chunks,
            std::vector<size_t> const& offsets)
    {
        auto const& items = list.getItems();

        std::vector<float> data(
                (offsets.back() + blockBytes) / sizeof(float),
                0.0f);
        for (size_t k = 0; k < chunks.size(); ++k)
        {
            float* out = data.data() + offsets[k] / sizeof(float);
            for (size_t i : chunks[k].items)
            {
                ObjectData const& object = items[i].object;
                writeMatrix(out, object.model);
                writeMatrix(out + 16, normalMatrix(object.model));
                std::copy_n(object.color.data(), 4, out + 32);
                std::copy_n(object.params.data(), 4, out + 36);
                out += itemFloats;
            }
        }
        return data;
    }
} // anonymous namespace

void Renderer::draw(
        ase::RenderContext& context,
        ase::CommandBuffer& commands,
        ase::Framebuffer const& target,
        View const& view,
        Environment const& environment,
        DrawList const& list)
{
    if (!frameUniforms_)
    {
        frameUniforms_.emplace(context.makeUniformBuffer());
        itemUniforms_.emplace(context.makeUniformBuffer());
    }

    commands.pushUpload(
            *frameUniforms_,
            ase::Buffer(frameBlock(view, environment)),
            ase::Usage::StreamDraw);

    auto const& items = list.getItems();
    std::vector<Chunk> const chunks = makeChunks(list, maxInstances);
    std::vector<size_t> const offsets = chunkOffsets(chunks);
    if (!chunks.empty())
    {
        commands.pushUpload(
                *itemUniforms_,
                ase::Buffer(itemBlocks(list, chunks, offsets)),
                ase::Usage::StreamDraw);
    }

    for (size_t k = 0; k < chunks.size(); ++k)
    {
        Chunk const& chunk = chunks[k];
        DrawItem const& item = items[chunk.items.front()];
        MeshBuffers const& buffers = getMesh(context, commands, item.mesh);

        commands.push(
                target,
                getPipeline(context, item.material, item.mesh),
                getUniformSet(context, offsets[k]),
                buffers.vertices,
                buffers.indices,
                {},
                chunk.z,
                static_cast<uint32_t>(chunk.items.size()));
    }

    evictUnused();
}

void Renderer::release()
{
    meshes_.clear();
    programs_.clear();
    pipelines_.clear();
    frameUniforms_.reset();
    itemUniforms_.reset();
    uniformSets_.clear();
}

Renderer::MeshBuffers const& Renderer::getMesh(
        ase::RenderContext& context,
        ase::CommandBuffer& commands,
        std::shared_ptr<Mesh const> const& mesh)
{
    if (MeshBuffers const* found = meshes_.find(mesh.get()))
    {
        return *found;
    }

    MeshBuffers buffers{ context.makeVertexBuffer(), std::nullopt };
    commands.pushUpload(
            buffers.vertices,
            ase::Buffer(mesh->getVertices()),
            ase::Usage::StaticDraw);

    if (!mesh->getIndices().empty())
    {
        buffers.indices.emplace(context.makeIndexBuffer());
        commands.pushUpload(
                *buffers.indices,
                ase::Buffer(mesh->getIndices()),
                ase::Usage::StaticDraw);
    }

    return meshes_.insert(mesh, std::move(buffers));
}

ase::Pipeline const& Renderer::getPipeline(
        ase::RenderContext& context,
        std::shared_ptr<Material const> const& material,
        std::shared_ptr<Mesh const> const& mesh)
{
    auto const key = std::make_pair(material.get(), mesh.get());
    auto i = pipelines_.find(key);
    if (i != pipelines_.end())
    {
        return i->second;
    }

    ase::Program const* program = programs_.find(material.get());
    if (!program)
    {
        program = &programs_.insert(
                material,
                context.makeProgram(
                        context.makeVertexShader(
                                std::string(prelude)
                                + vertexPrefix
                                + material->getVertexSource()
                                + vertexSuffix),
                        context.makeFragmentShader(
                                std::string(prelude)
                                + fragmentPrefix
                                + material->getFragmentSource())));
    }
    ase::VertexSpec spec(*program, mesh->getLayout());

    ase::Pipeline pipeline = material->isBlended()
        ? context.makePipelineWithBlend(
                *program,
                std::move(spec),
                ase::BlendMode::One,
                ase::BlendMode::OneMinusSrcAlpha,
                material->getCullMode())
        : context.makePipeline(
                *program,
                std::move(spec),
                material->getCullMode());

    return pipelines_.emplace(key, std::move(pipeline)).first->second;
}

ase::UniformSet const& Renderer::getUniformSet(
        ase::RenderContext& context,
        size_t offset)
{
    size_t const slot = offset / offsetAlignment;
    while (uniformSets_.size() <= slot)
    {
        ase::UniformSet set = context.makeUniformSet();
        set.bindUniformBufferRange(
                0,
                ase::UniformBufferRange{
                    0,
                    frameFloats * sizeof(float),
                    *frameUniforms_ });
        set.bindUniformBufferRange(
                1,
                ase::UniformBufferRange{
                    uniformSets_.size() * offsetAlignment,
                    blockBytes,
                    *itemUniforms_ });
        uniformSets_.push_back(std::move(set));
    }

    return uniformSets_[slot];
}

void Renderer::evictUnused()
{
    for (Mesh const* mesh : meshes_.evictUnshared())
    {
        eraseIf(pipelines_, [mesh](auto const& entry)
                {
                    return entry.first.second == mesh;
                });
    }

    for (Material const* material : programs_.evictUnshared())
    {
        eraseIf(pipelines_, [material](auto const& entry)
                {
                    return entry.first.first == material;
                });
    }
}

} // namespace r3
