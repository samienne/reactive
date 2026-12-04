#include "renderer.h"

#include "r3/pass.h"

#include <ase/commandbuffer.h>
#include <ase/rendercontext.h>
#include <ase/renderqueue.h>

#include <utility>

namespace r3
{

Pass::~Pass() = default;

ForwardPass::ForwardPass(Source<Forward> setup) :
    setup_(std::move(setup)),
    renderer_(std::make_unique<Renderer>())
{
}

ForwardPass::ForwardPass(
        Source<Camera> camera,
        ProviderList providers,
        Environment environment) :
    ForwardPass(constant(Forward{
                std::move(camera),
                std::move(providers),
                constant(std::move(environment)),
                }))
{
}

ForwardPass::~ForwardPass() = default;

void ForwardPass::render(
        ase::RenderContext& context,
        ase::Framebuffer const& target,
        ase::Vector2i size,
        Time time)
{
    Forward const setup = setup_.read(time);
    Environment const environment = setup.environment.read(time);
    View const view = makeView(setup.camera.read(time), size);

    DrawList list = collect(setup.providers, view, time);
    list.sort();

    ase::Vector3f const& background = environment.background;

    ase::CommandBuffer commands;
    commands.pushClear(
            target,
            background.x(),
            background.y(),
            background.z(),
            1.0f);
    renderer_->draw(context, commands, target, view, environment, list);
    context.getMainRenderQueue().submit(std::move(commands));
}

void ForwardPass::release()
{
    renderer_->release();
}

} // namespace r3
