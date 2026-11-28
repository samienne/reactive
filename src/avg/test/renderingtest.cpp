#include <avg/brush.h>
#include <avg/color.h>
#include <avg/drawing.h>
#include <avg/painter.h>
#include <avg/pathbuilder.h>
#include <avg/rendering.h>
#include <avg/shape.h>

#include <ase/commandbuffer.h>
#include <ase/dummyplatform.h>
#include <ase/framebuffer.h>
#include <ase/platform.h>
#include <ase/rendercontext.h>

#include <btl/runloop.h>

#include <pmr/new_delete_resource.h>

#include <gtest/gtest.h>

#include <vector>

using namespace avg;

namespace
{
    size_t const vertexSize = 7;

    pmr::memory_resource* memory()
    {
        return pmr::new_delete_resource();
    }

    Drawing fillRect(Color const& color)
    {
        return Shape(PathBuilder(memory())
                .start(0.0f, 0.0f)
                .lineTo(10.0f, 0.0f)
                .lineTo(10.0f, 10.0f)
                .lineTo(0.0f, 10.0f)
                .close()
                .build())
            .fill(Brush(color));
    }

    struct Rendered
    {
        ase::CommandBuffer commands;

        std::vector<ase::DrawCommand const*> draws() const
        {
            std::vector<ase::DrawCommand const*> result;
            for (auto const& command : commands)
            {
                if (auto draw = std::get_if<ase::DrawCommand>(&command))
                    result.push_back(draw);
            }
            return result;
        }

        std::vector<float> vertices(ase::DrawCommand const& draw) const
        {
            for (auto const& command : commands)
            {
                auto upload = std::get_if<ase::BufferUploadCommand>(&command);
                if (!upload)
                    continue;

                auto vb = std::get_if<ase::VertexBuffer>(&upload->target);
                if (!vb || *vb != draw.getVertexBuffer())
                    continue;

                auto data = upload->data.mapRead<float>();
                return std::vector<float>(data,
                        data + upload->data.getSize() / sizeof(float));
            }
            return {};
        }
    };

    class Rendering : public ::testing::Test
    {
    protected:
        Rendering() :
            platform_(ase::makeDummyPlatform(loop_)),
            context_(platform_.makeRenderContext()),
            painter_(memory(), context_)
        {
        }

        Rendered render(Drawing const& drawing)
        {
            Rendered result;
            ase::Framebuffer framebuffer = context_.makeFramebuffer();
            avg::render(memory(), result.commands, context_, framebuffer,
                    ase::Vector2i(100, 100), 1.0f, painter_, drawing);
            return result;
        }

        btl::RunLoop loop_;
        ase::Platform platform_;
        ase::RenderContext context_;
        Painter painter_;
    };
} // anonymous namespace

TEST_F(Rendering, opaqueFirstThenBlendedInPaintOrder)
{
    Color const red(1.0f, 0.0f, 0.0f, 0.5f);
    Color const green(0.0f, 1.0f, 0.0f, 1.0f);
    Color const blue(0.0f, 0.0f, 1.0f, 0.5f);

    Drawing drawing(memory());
    drawing += fillRect(red);
    drawing += fillRect(green);
    drawing += fillRect(blue);

    auto rendered = render(drawing);
    auto draws = rendered.draws();
    ASSERT_EQ(2u, draws.size());

    EXPECT_EQ(painter_.getPipeline(Brush(green)), draws[0]->getPipeline());
    EXPECT_EQ(painter_.getPipeline(Brush(red)), draws[1]->getPipeline());

    auto opaque = rendered.vertices(*draws[0]);
    ASSERT_FALSE(opaque.empty());
    for (size_t i = 0; i < opaque.size(); i += vertexSize)
        EXPECT_FLOAT_EQ(1.0f, opaque[i + 1]);

    auto blended = rendered.vertices(*draws[1]);
    ASSERT_FALSE(blended.empty());
    EXPECT_FLOAT_EQ(0.5f, blended[0]);
    EXPECT_FLOAT_EQ(0.5f, blended[blended.size() - vertexSize + 2]);

    bool seenBlue = false;
    for (size_t i = 0; i < blended.size(); i += vertexSize)
    {
        seenBlue = seenBlue || blended[i + 2] > 0.0f;
        if (seenBlue)
            EXPECT_FLOAT_EQ(0.0f, blended[i]);
    }
}

TEST_F(Rendering, drawsCarryTheirVerticesZ)
{
    Drawing drawing(memory());
    drawing += fillRect(Color(1.0f, 0.0f, 0.0f, 0.5f));
    drawing += fillRect(Color(0.0f, 1.0f, 0.0f, 1.0f));

    auto rendered = render(drawing);
    auto draws = rendered.draws();
    ASSERT_EQ(2u, draws.size());

    for (auto draw : draws)
    {
        auto vertices = rendered.vertices(*draw);
        ASSERT_FALSE(vertices.empty());
        EXPECT_FLOAT_EQ(vertices[6], draw->getZ());
    }

    EXPECT_GT(draws[1]->getZ(), draws[0]->getZ());
}
