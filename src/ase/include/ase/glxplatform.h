#pragma once

#include "glplatform.h"

#include "asevisibility.h"

#include <btl/runloop.h>

#include <tracy/Tracy.hpp>

#include <GL/glx.h>
#include <X11/Xlib.h>

#include <functional>
#include <string>
#include <mutex>

namespace ase
{
    struct Dispatched;
    class GlxWindow;
    class GlxContext;
    class GlxPlatformDeferred;

    class ASE_EXPORT GlxPlatform : public GlPlatform
    {
    public:
        typedef std::mutex Mutex;
        typedef std::unique_lock<LockableBase(Mutex)> Lock;

        explicit GlxPlatform(btl::RunLoop& loop);
        GlxPlatform(GlxPlatform const& other) = delete;
        ~GlxPlatform();

        GlxPlatform const& operator=(GlxPlatform const& other) = delete;

        Display* getDisplay();

        Lock lockX();

        std::vector<XEvent> getEvents(Lock const&);

        float getScalingFactor() const;

        // From Platform
        Window makeWindow(RenderContext& context, Vector2i size,
                bool headless) override;
        RenderContext makeRenderContext() override;

    protected:
        void handleEvents() override;
        DisplayTiming displayTiming() override;
        btl::NativeHandle wakeSource() override;
        std::vector<std::weak_ptr<WindowBase>>& getRenderWindows() override;

    private:
        friend class GlxRenderContext;
        friend class GlxContext;
        friend class GlxPlatformDeferred;

        GLXContext createGlxContext(Lock const& lock);
        void destroyGlxContext(Lock const& lock, GLXContext context);
        void makeGlxContextCurrent(Dispatched, Lock const& lock,
                GLXContext context, GLXDrawable drawable);
        void swapGlxBuffers(Dispatched, Lock const& lock, GLXDrawable drawable);

        // The swap interval for a window: 1, or -1 (adaptive) when it allows
        // tearing and GLX_EXT_swap_control_tear is supported.
        int glxSwapInterval(bool tearingAllowed) const;
        void setGlxSwapInterval(Dispatched,
                Lock const& lock,
                GLXDrawable drawable,
                int interval);

        friend class GlxWindow;
        friend class GlxWindowDeferred;
        GLXFBConfig getGlxFbConfig() const;

    private:
        inline GlxPlatformDeferred* d() { return deferred_; }
        inline GlxPlatformDeferred const* d() const { return deferred_; }
        GlxPlatformDeferred* deferred_;
    };
}

