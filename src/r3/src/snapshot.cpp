#include "r3/snapshot.h"

#include "r3/pass.h"

#include <ase/commandbuffer.h>
#include <ase/format.h>
#include <ase/framebuffer.h>
#include <ase/renderbuffer.h>
#include <ase/rendercontext.h>
#include <ase/renderqueue.h>
#include <ase/texture.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <fstream>
#include <future>
#include <memory>
#include <stdexcept>
#include <utility>

namespace r3
{

ase::ReadbackImage snapshot(
        ase::RenderContext& context,
        Pass& pass,
        ase::Vector2i size,
        Time time)
{
    ase::Texture color = context.makeTexture(size, ase::FORMAT_SRGBA);
    ase::Renderbuffer depth = context.makeRenderbuffer(
            size,
            ase::FORMAT_DEPTH16);
    ase::Framebuffer target = context.makeFramebuffer();
    target.setColorTarget(0, color);
    target.setDepthTarget(depth);

    pass.render(context, target, size, time);

    auto promise = std::make_shared<std::promise<ase::ReadbackImage>>();
    auto result = promise->get_future();

    ase::CommandBuffer commands;
    commands.pushReadback(target)
        .then([promise](ase::ReadbackImage image)
            {
                promise->set_value(std::move(image));
            })
        .onFailure([promise](std::exception_ptr error)
            {
                promise->set_exception(std::move(error));
            })
        .detach();
    context.getMainRenderQueue().submit(std::move(commands));

    if (result.wait_for(std::chrono::seconds(10))
            != std::future_status::ready)
    {
        // The queue may still hold the target, and flushing would block on
        // a hung render thread: leak the target so that its last reference
        // never drops there.
        struct Kept
        {
            ase::Texture color;
            ase::Renderbuffer depth;
            ase::Framebuffer target;
        };
        static_cast<void>(new Kept{
                std::move(color),
                std::move(depth),
                std::move(target) });
        throw SnapshotTimeout("r3::snapshot: no pixels within 10 s");
    }

    // The pixels arrive while the queue still holds the submitted commands.
    // Dropping the last reference to a GL framebuffer on the render thread
    // deadlocks it, so let the queue release its references first.
    context.getMainRenderQueue().flush();

    return result.get();
}

void writePpm(std::string const& path, ase::ReadbackImage const& image)
{
    std::ofstream file(path, std::ios::binary);
    if (!file)
    {
        throw std::runtime_error("r3::writePpm: cannot open " + path);
    }

    file << "P6\n" << image.size.x() << " " << image.size.y() << "\n255\n";

    size_t const count = image.pixels.size() / 4;
    for (size_t i = 0; i < count; ++i)
    {
        file.write(
                reinterpret_cast<char const*>(image.pixels.data() + i * 4),
                3);
    }

    if (!file)
    {
        throw std::runtime_error("r3::writePpm: cannot write " + path);
    }
}

int linearToSrgb8(float linear)
{
    float const c = std::isnan(linear)
        ? 0.0f
        : std::clamp(linear, 0.0f, 1.0f);
    float const encoded = c <= 0.0031308f
        ? c * 12.92f
        : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
    return static_cast<int>(std::lround(encoded * 255.0f));
}

} // namespace r3
