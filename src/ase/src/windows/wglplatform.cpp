// Must precede any header that pulls in windows.h: it brings in winsock2 first,
// which blocks the older winsock.h that windows.h would otherwise include.
#include <btl/win32/nativehandle_win32.h>

#include "wglplatform.h"

#include "wglvblankwaiter.h"
#include "wglwindow.h"
#include "wglrendercontext.h"
#include "offscreenwindow.h"

#include "commandbuffer.h"
#include "renderqueue.h"
#include "rendercontext.h"
#include "window.h"
#include "platform.h"
#include "debug.h"

#include "tracy/Tracy.hpp"

#include <btl/future.h>
#include <btl/runloop.h>

#include <windows.h>
#include <dwmapi.h>

#include <GL/gl.h>
#include <GL/wglext.h>

#include <shellscalingapi.h>

#include <chrono>
#include <unordered_map>
#include <iostream>
#include <queue>
#include <algorithm>

namespace ase
{

std::unordered_map<HWND, std::weak_ptr<WglWindow>> windows;

LRESULT CALLBACK wndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    auto i = windows.find(hwnd);
    if (i != windows.end())
    {
        if (auto p = i->second.lock())
            return p->handleWindowsEvent(hwnd, uMsg, wParam, lParam);
    }

    return DefWindowProc(hwnd, uMsg, wParam, lParam);
}

namespace
{
    constexpr std::chrono::seconds kFallbackPeriodAge{ 1 };

    std::chrono::nanoseconds qpcToDuration(LONGLONG ticks, LONGLONG frequency)
    {
        return std::chrono::nanoseconds(ticks / frequency * 1000000000
                + ticks % frequency * 1000000000 / frequency);
    }

    std::optional<DWORD> displayFrequency(wchar_t const* device)
    {
        DEVMODEW mode = {};
        mode.dmSize = sizeof(mode);
        if (!EnumDisplaySettingsW(device, ENUM_CURRENT_SETTINGS, &mode))
            return std::nullopt;

        // 0 and 1 stand for the hardware's default rate.
        if (mode.dmDisplayFrequency <= 1)
            return std::nullopt;

        return mode.dmDisplayFrequency;
    }

    // The fastest refresh rate among the displays the windows are on, or the
    // primary display's when no window has one.
    std::optional<DWORD> fastestDisplayFrequency()
    {
        std::optional<DWORD> fastest;
        for (auto const& [hwnd, window] : windows)
        {
            MONITORINFOEXW info = {};
            info.cbSize = sizeof(info);
            HMONITOR monitor = MonitorFromWindow(hwnd,
                    MONITOR_DEFAULTTOPRIMARY);
            if (!GetMonitorInfoW(monitor, &info))
                continue;

            auto frequency = displayFrequency(info.szDevice);
            if (frequency && (!fastest || *frequency > *fastest))
                fastest = frequency;
        }

        return fastest ? fastest : displayFrequency(nullptr);
    }
} // namespace

HWND createDummyWindow()
{
    WNDCLASS wc = {};

    HINSTANCE hInst = GetModuleHandle(NULL);

    wc.lpfnWndProc = (WNDPROC)DefWindowProc;
    wc.hInstance = hInst;
    wc.lpszClassName = "DummyWindowClass";
    wc.style = CS_OWNDC;

    RegisterClass(&wc);

    HWND hwnd = CreateWindowEx(
            0,
            "DummyWindowClass",
            "DummyWindow",
            WS_DISABLED,
            CW_USEDEFAULT, CW_USEDEFAULT,
            1, 1,
            NULL, // parent
            NULL, // Menu
            hInst,
            NULL // Additional application data
            );

    if (hwnd == 0)
        throw std::runtime_error("Unable to create window");

    return hwnd;
}

HGLRC createDummyContext(PIXELFORMATDESCRIPTOR pfd, HWND dummyWindow)
{
    HDC dummyDc = GetDC(dummyWindow);
    int dummyPixelFormat = ChoosePixelFormat(dummyDc, &pfd);
    SetPixelFormat(dummyDc, dummyPixelFormat, &pfd);

    HGLRC dummyContext = wglCreateContext(dummyDc);

    return dummyContext;
}

PFNWGLCREATECONTEXTATTRIBSARBPROC getWglCreateContextAttribsARB(
        HDC dc, HGLRC context)
{
    wglMakeCurrent(dc, context);

    PFNWGLCREATECONTEXTATTRIBSARBPROC wglCreateContextAttribsARB =
        (PFNWGLCREATECONTEXTATTRIBSARBPROC) wglGetProcAddress(
                "wglCreateContextAttribsARB");

    wglMakeCurrent(NULL, NULL);

    if (!wglCreateContextAttribsARB)
        throw std::runtime_error("Unable to get wglCreateContextAttribsARB.");

    return wglCreateContextAttribsARB;
}


WglPlatform::WglPlatform(btl::RunLoop& loop) :
    GlPlatform(loop)
{
    try
    {
        SetProcessDpiAwareness(PROCESS_PER_MONITOR_DPI_AWARE);

        dummyWindow_ = createDummyWindow();
        if (!dummyWindow_)
            throw std::runtime_error("Unable to create a dummy window.");

        dummyDc_ = GetDC(dummyWindow_);
        if (!dummyDc_)
            throw std::runtime_error("No dummy DC available.");

        dummyContext_ = createDummyContext(getPixelFormatDescriptor(),
                dummyWindow_);
        if (!dummyContext_)
            throw std::runtime_error("Unable to create a dummy context");

        wglCreateContextAttribsARB_ = getWglCreateContextAttribsARB(
                dummyDc_, dummyContext_);
    }
    catch(std::exception& e)
    {
        std::cout << e.what() << std::endl;
        throw;
    }

    WNDCLASS wc = {};

    HINSTANCE hInst = GetModuleHandle(NULL);

    wc.lpfnWndProc = (WNDPROC)wndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = "MainWindowClass";
    wc.style = CS_OWNDC;

    RegisterClass(&wc);

    vblankWaiter_ = std::make_unique<VblankWaiter>(
            [this](VblankWaiter::Clock::time_point time)
            {
                deliverVblank(time);
            },
            [this]()
            {
                requestFrame();
            });
}

WglPlatform::~WglPlatform()
{
    vblankWaiter_.reset();

    wglMakeCurrent(nullptr, nullptr);
    if (dummyContext_)
        wglDeleteContext(dummyContext_);

    if (dummyWindow_)
        DestroyWindow(dummyWindow_);
}

Platform makeDefaultPlatform(btl::RunLoop& loop)
{
    return Platform(std::make_shared<WglPlatform>(loop));
}

bool WglPlatform::isBackgroundQueueEnabled() const
{
    return false;
}

HGLRC WglPlatform::createRawContext(HGLRC shareContext)
{
    int const attribs[] = {
        WGL_CONTEXT_MAJOR_VERSION_ARB, 3,
        WGL_CONTEXT_MINOR_VERSION_ARB, 3,
        WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
        0
    };

    wglMakeCurrent(dummyDc_, dummyContext_);
    HGLRC context = wglCreateContextAttribsARB_(dummyDc_, shareContext,
            attribs);

    if (!context)
    {
        // Some drivers add an HRESULT facility to the ARB error codes.
        DWORD const code = ::GetLastError() & 0xffff;
        std::string error;
        if (code == ERROR_INVALID_VERSION_ARB)
        {
            error = "the driver does not support OpenGL 3.3";
        }
        else if (code == ERROR_INVALID_PROFILE_ARB)
        {
            error = "the driver does not support the core profile";
        }
        else
        {
            error = getLastErrorString();
        }

        wglMakeCurrent(nullptr, nullptr);
        std::cout << error << std::endl;
        throw std::runtime_error(
                "Unable to create an OpenGL 3.3 core profile context: "
                + error);
    }

    wglMakeCurrent(nullptr, nullptr);

    return context;
}

bool WglPlatform::isVblankPaced() const
{
    return vblankWaiter_->isAvailable();
}

void WglPlatform::displayChanged()
{
    vblankWaiter_->retry();
}

HDC WglPlatform::getDummyDc() const
{
    return dummyDc_;
}

PIXELFORMATDESCRIPTOR WglPlatform::getPixelFormatDescriptor() const
{
    PIXELFORMATDESCRIPTOR pfd = {};

    pfd.nSize = sizeof(pfd);
    pfd.dwFlags = PFD_DOUBLEBUFFER | PFD_SUPPORT_OPENGL | PFD_DRAW_TO_WINDOW;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;

    return pfd;
}

std::string WglPlatform::getLastErrorString()
{
    DWORD errorMessageId = ::GetLastError();
    if (!errorMessageId)
        return std::string();

    LPSTR msgBuffer = nullptr;
    size_t size = FormatMessage(
            FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
            FORMAT_MESSAGE_IGNORE_INSERTS,
            nullptr,
            errorMessageId,
            MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
            (LPSTR)&msgBuffer, 0,
            nullptr);

    std::string msg(msgBuffer, size);

    LocalFree(msgBuffer);

    return msg;
}

Window WglPlatform::makeWindow(RenderContext& context, Vector2i size,
        bool headless)
{
    if (headless)
    {
        auto window = std::make_shared<OffscreenWindow>(*this, context, size);
        renderWindows_.push_back(window);
        return Window(std::move(window));
    }

    try
    {
        auto wglWindow = std::make_shared<WglWindow>(*this, context, size, 1.0f);
        // Assign rather than insert: Windows reuses an HWND once its window is
        // gone, and an expired entry under that handle lingers here until the
        // next pass of handleEvents(), where insert() would keep it and leave
        // the new window without a receiver for its events.
        windows[wglWindow->getHwnd()] = wglWindow;
        renderWindows_.push_back(wglWindow);
        return Window(std::move(wglWindow));
    }
    catch(std::exception& e)
    {
        std::cout << "error:" << e.what() << std::endl;
        throw;
    }
}

void WglPlatform::handleEvents()
{
    MSG msg;

    while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE) != 0)
    {
        //std::cout << msg.message << std::endl;
        TranslateMessage(&msg);
        DispatchMessage(&msg);

        if (msg.message == WM_QUIT)
            break;
    }

    // Drop expired weak pointers to windows
    auto i = windows.begin();
    while (i != windows.end())
    {
        if (i->second.expired())
            i = windows.erase(i);
        else
            ++i;
    }

    renderWindows_.erase(
            std::remove_if(renderWindows_.begin(), renderWindows_.end(),
                [](auto& w) { return w.expired(); }),
            renderWindows_.end());
}

RenderContext WglPlatform::makeRenderContext()
{
    HGLRC fgContext = createRawContext(nullptr);
    HGLRC bgContext = nullptr;
    try
    {
        bgContext = createRawContext(fgContext);
    }
    catch (...)
    {
        wglDeleteContext(fgContext);
        throw;
    }

    return RenderContext(std::make_shared<WglRenderContext>(*this,
                fgContext, bgContext));
}

PlatformBase::DisplayTiming WglPlatform::displayTiming()
{
    DisplayTiming timing;

    DWM_TIMING_INFO info = {};
    info.cbSize = sizeof(info);
    LARGE_INTEGER frequency;
    LARGE_INTEGER counter;
    if (SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &info))
            && info.qpcRefreshPeriod > 0
            && QueryPerformanceFrequency(&frequency)
            && QueryPerformanceCounter(&counter))
    {
        auto now = std::chrono::steady_clock::now();
        timing.period = std::chrono::duration_cast<std::chrono::microseconds>(
                qpcToDuration(static_cast<LONGLONG>(info.qpcRefreshPeriod),
                    frequency.QuadPart));
        timing.vblank = now
            - qpcToDuration(
                    counter.QuadPart - static_cast<LONGLONG>(info.qpcVBlank),
                    frequency.QuadPart);

        if (timing.period.count() > 0)
        {
            vblankWaiter_->setPeriod(timing.period);
            return timing;
        }
    }

    auto now = std::chrono::steady_clock::now();
    if (!fallbackReadAt_ || now - *fallbackReadAt_ >= kFallbackPeriodAge)
    {
        fallbackReadAt_ = now;
        auto rate = fastestDisplayFrequency();
        fallbackPeriod_ = rate
            ? std::chrono::microseconds(1000000 / *rate)
            : DisplayTiming{}.period;
    }

    timing.period = fallbackPeriod_;
    timing.vblank = std::nullopt;
    vblankWaiter_->setPeriod(timing.period);

    return timing;
}

bool WglPlatform::hasVblankWakes()
{
    return vblankWaiter_->isAvailable();
}

void WglPlatform::setVblankWakes(bool on)
{
    vblankWaiter_->setArmed(on);
}

btl::NativeHandle WglPlatform::wakeSource()
{
    // Wake the loop on the thread message queue; the loop drains it through
    // handleEvents().
    return btl::fromMessageQueue();
}

std::vector<std::weak_ptr<WindowBase>>& WglPlatform::getRenderWindows()
{
    // Each window carries its own context and backpressure now, so the loop
    // drives the render list without a context of its own.
    return renderWindows_;
}

} // namespace ase

