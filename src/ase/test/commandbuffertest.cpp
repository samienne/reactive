#include <ase/buffer.h>
#include <ase/commandbuffer.h>
#include <ase/dummyplatform.h>
#include <ase/platform.h>
#include <ase/rendercommand.h>
#include <ase/rendercontext.h>
#include <ase/renderqueue.h>
#include <ase/shader.h>
#include <ase/shaderinterface.h>
#include <ase/shaderlanguage.h>
#include <ase/uniformset.h>
#include <ase/vertexspec.h>

#include <btl/runloop.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

using namespace ase;

namespace
{
    void pushDraw(
            RenderContext& context,
            CommandBuffer& buffer,
            std::optional<uint32_t> instanceCount)
    {
        Program program = context.makeProgram(
                context.makeShader(ShaderStage::Vertex,
                        ShaderLanguage::Glsl330,
                        Buffer()),
                context.makeShader(ShaderStage::Fragment,
                        ShaderLanguage::Glsl330,
                        Buffer()),
                ShaderInterface());
        Pipeline pipeline = context.makePipeline(program, VertexSpec());

        if (instanceCount)
        {
            buffer.push(
                    context.makeFramebuffer(),
                    pipeline,
                    context.makeUniformSet(ShaderInterface()),
                    context.makeVertexBuffer(),
                    std::nullopt,
                    {},
                    0.0f,
                    *instanceCount);
        }
        else
        {
            buffer.push(
                    context.makeFramebuffer(),
                    pipeline,
                    context.makeUniformSet(ShaderInterface()),
                    context.makeVertexBuffer(),
                    std::nullopt,
                    {},
                    0.0f);
        }
    }
} // anonymous namespace

TEST(CommandBuffer, drawInstanceCount)
{
    btl::RunLoop loop;
    auto platform = makeDummyPlatform(loop);
    auto context = platform.makeRenderContext();

    CommandBuffer buffer;
    pushDraw(context, buffer, std::nullopt);
    pushDraw(context, buffer, 96u);
    pushDraw(context, buffer, 0u);

    std::vector<uint32_t> counts;
    for (auto const& command : buffer)
    {
        counts.push_back(std::get<DrawCommand>(command).getInstanceCount());
    }

    EXPECT_EQ((std::vector<uint32_t>{ 1, 96, 0 }), counts);

    context.getMainRenderQueue().submit(std::move(buffer));
}
