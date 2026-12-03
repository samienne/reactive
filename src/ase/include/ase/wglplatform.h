#pragma once

#include "glplatform.h"

#include "asevisibility.h"

#include <btl/runloop.h>

#include <windows.h>

#include <GL/gl.h>
#include <GL/wglext.h>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace ase
{
    class WindowBase;

    class ASE_EXPORT WglPlatform : public GlPlatform
    {
    public:
        explicit WglPlatform(btl::RunLoop& loop);
        virtual ~WglPlatform();

        WglPlatform(WglPlatform const&) = delete;
        WglPlatform& operator=(WglPlatform const&) = delete;

        bool isBackgroundQueueEnabled() const override;

        HGLRC createRawContext(HGLRC shareContext);
        HDC getDummyDc() const;
        PIXELFORMATDESCRIPTOR getPixelFormatDescriptor() const;

        static std::string getLastErrorString();

        // From PlatformImpl
        Window makeWindow(RenderContext& context, Vector2i size,
                bool headless) override;
        RenderContext makeRenderContext() override;

    protected:
        void handleEvents() override;
        DisplayTiming displayTiming() override;
        btl::NativeHandle wakeSource() override;
        std::vector<std::weak_ptr<WindowBase>>& getRenderWindows() override;

    private:
        HWND dummyWindow_ = nullptr;
        HGLRC dummyContext_ = nullptr;
        HDC dummyDc_ = nullptr;
        PFNWGLCREATECONTEXTATTRIBSARBPROC wglCreateContextAttribsARB_ = nullptr;

        // Every window this platform makes, real or offscreen; the run loop
        // draws them all from here. Real windows are also in the HWND map (used
        // for message routing), which an offscreen window has no place in.
        std::vector<std::weak_ptr<WindowBase>> renderWindows_;

        // The display-mode period used when DWM gives no timing, re-read at
        // most once a second.
        std::chrono::microseconds fallbackPeriod_ = DisplayTiming{}.period;
        std::optional<std::chrono::steady_clock::time_point> fallbackReadAt_;
    };

} // namespace ase

