#pragma once

#include "provider.h"
#include "source.h"
#include "view.h"

#include "r3visibility.h"

#include <ase/framebuffer.h>
#include <ase/vector.h>

#include <memory>

namespace ase
{
    class RenderContext;
}

namespace r3
{
    class Renderer;

    /**
     * @brief The light and background a pass renders with.
     *
     * Colours are linear. @c lightDirection points towards the light.
     * Surfaces fade into @c background until they are @c fogDistance from
     * the eye.
     */
    struct Environment
    {
        ase::Vector3f lightDirection = ase::Vector3f(0.4f, 0.8f, 0.45f);
        ase::Vector3f lightColor = ase::Vector3f(1.0f, 0.92f, 0.8f);
        ase::Vector3f ambient = ase::Vector3f(0.22f, 0.25f, 0.3f);
        ase::Vector3f background = ase::Vector3f(0.12f, 0.15f, 0.2f);
        float fogDistance = 120.0f;
    };

    /**
     * @brief What a ForwardPass draws: the camera, the providers and the
     * environment, each read at the frame time.
     */
    struct Forward
    {
        Source<Camera> camera;
        ProviderList providers;
        Source<Environment> environment;
    };

    /**
     * @brief Renders frames into a framebuffer of a given size.
     */
    class R3_EXPORT Pass
    {
    public:
        virtual ~Pass();

        /**
         * @brief Submits one frame at @p time to @p context's main queue,
         * drawing into @p target of @p size pixels.
         *
         * The target needs a depth attachment. Call from the thread that
         * submits to @p context, and use one context until release().
         */
        virtual void render(
                ase::RenderContext& context,
                ase::Framebuffer const& target,
                ase::Vector2i size,
                Time time) = 0;

        /**
         * @brief Frees everything made from the context.
         *
         * Call before the context is destroyed. The next render() starts
         * afresh.
         */
        virtual void release() = 0;
    };

    /**
     * @brief Clears the target to the environment's background and draws
     * what the providers emit for the view of the camera, with depth.
     */
    class R3_EXPORT ForwardPass : public Pass
    {
    public:
        /**
         * @brief A pass drawing what @p setup holds at each frame time.
         *
         * A new setup keeps the renderer, so its caches keep everything the
         * old and the new setup share.
         */
        explicit ForwardPass(Source<Forward> setup);

        /**
         * @brief A pass drawing a fixed setup.
         */
        ForwardPass(
                Source<Camera> camera,
                ProviderList providers,
                Environment environment = {});

        ForwardPass(ForwardPass const&) = delete;
        ForwardPass& operator=(ForwardPass const&) = delete;

        ~ForwardPass() override;

        void render(
                ase::RenderContext& context,
                ase::Framebuffer const& target,
                ase::Vector2i size,
                Time time) override;

        void release() override;

    private:
        Source<Forward> setup_;
        std::unique_ptr<Renderer> renderer_;
    };
} // namespace r3
