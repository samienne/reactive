#include "glxplatform.h"

#include "glxrendercontext.h"
#include "glxcontext.h"
#include "glxwindow.h"
#include "offscreenwindow.h"
#include "dispatcher.h"

#include "commandbuffer.h"
#include "rendercontext.h"
#include "renderqueue.h"
#include "platform.h"

#include "debug.h"

#include <btl/runloop.h>
#include <btl/posix/nativehandle_posix.h>

#include <GL/glx.h>

#include <X11/extensions/sync.h>

#include <tracy/Tracy.hpp>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>
#include <algorithm>
#include <stdexcept>
#include <utility>
#include <unordered_set>
#include <queue>

#include <cstdlib>

#define GLX_CONTEXT_MAJOR_VERSION_ARB       0x2091
#define GLX_CONTEXT_MINOR_VERSION_ARB       0x2092

namespace ase
{

Platform makeDefaultPlatform(btl::RunLoop& loop)
{
    return Platform(std::make_shared<GlxPlatform>(loop));
}

typedef GLXContext (*glXCreateContextAttribsArbProc)(Display*, GLXFBConfig,
        GLXContext, Bool, const int*);
static glXCreateContextAttribsArbProc glXCreateContextAttribsARB = 0;

typedef Bool (*glXGetMscRateOmlProc)(Display*,
        GLXDrawable,
        int32_t*,
        int32_t*);

namespace
{
    constexpr std::chrono::seconds kPeriodAge{ 1 };
} // namespace

static bool ctxErrorOccurred = false;
static int ctxErrorHandler(Display* /*dpy*/, XErrorEvent* /*ev*/)
{
    ctxErrorOccurred = true;
    return 0;
}

static int doubleBufferAttributes[] = {
    GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT,
    GLX_RENDER_TYPE,   GLX_RGBA_BIT,
    GLX_X_VISUAL_TYPE, GLX_TRUE_COLOR,
    GLX_DOUBLEBUFFER,  True,
    GLX_RED_SIZE,      8,
    GLX_GREEN_SIZE,    8,
    GLX_BLUE_SIZE,     8,
    GLX_DEPTH_SIZE,    24,
#ifdef GL_EXT_framebuffer_sRGB
    GLX_FRAMEBUFFER_SRGB_CAPABLE_EXT, True,
#endif
    None
};

int dummyBufferAttributes[] = {
    GLX_DRAWABLE_TYPE, GLX_PBUFFER_BIT,
    GLX_PBUFFER_WIDTH, 1,
    GLX_PBUFFER_HEIGHT, 1,
    GLX_PRESERVED_CONTENTS, False,
    None
};

class GlxPlatformDeferred
{
public:
    GlxPlatformDeferred(GlxPlatform& platform);
    ~GlxPlatformDeferred();

    void destroy();
    void printGlInfo();

    void initGl();
    void deinitGl();

private:
    inline GlxPlatform* q() { return &platform_; }
    inline GlxPlatform const* q() const { return &platform_; }

private:
    friend class GlxPlatform;

    GlxPlatform& platform_;

    //GlxPlatform::Mutex mutex_;
    TracyLockable(GlxPlatform::Mutex, mutex_);

    Atom wmDelete_ = 0;
    Atom wmProtocols_ = 0;
    Atom wmSyncRequest_ = 0;

    Display* dpy_ = nullptr;
    GLXFBConfig* configs_ = nullptr;
    size_t configCount_ = 0;
    GLXDrawable dummyBuffer_ = 0;
    std::unordered_set<GLXContext> glxContexts_;
    // X windows, for routing X events; only real windows are here.
    std::vector<std::weak_ptr<GlxWindow>> windows_;
    // Every window, real or offscreen; the run loop draws them all from here.
    std::vector<std::weak_ptr<WindowBase>> renderWindows_;
    bool gl3Enabled_ = true;
    bool gl4Enabled_ = false;
    bool xsync_ = false;

    // The refresh period from GLX_OML_sync_control, re-read at most once a
    // second since the query is an X round trip under the X lock.
    glXGetMscRateOmlProc getMscRate_ = nullptr;

    // GLX_EXT_swap_control, and whether GLX_EXT_swap_control_tear allows a
    // negative (adaptive) interval.
    PFNGLXSWAPINTERVALEXTPROC swapInterval_ = nullptr;
    bool swapControlTear_ = false;
    std::optional<std::chrono::microseconds> period_;
    std::optional<std::chrono::steady_clock::time_point> periodReadAt_;
};

GlxPlatformDeferred::GlxPlatformDeferred(GlxPlatform& platform) :
    platform_(platform)
{
    //DBG("GlxPlatform size: %1 bytes.", sizeof(GlxPlatform));
    //DBG("GlxPlatformDeferred size: %1 bytes.", sizeof(GlxPlatformDeferred));
    //DBG("GlxContext size: %1 bytes.", sizeof(GlxContext));
    //DBG("GlxRenderContext size: %1 bytes.", sizeof(GlxRenderContext));
    //DBG("GlxWindow size: %1 bytes.", sizeof(GlxWindow));
}

GlxPlatformDeferred::~GlxPlatformDeferred()
{
    destroy();
}

void GlxPlatformDeferred::destroy()
{
    //deinitGl();

    if (configs_)
        XFree(configs_);
    configs_ = 0;

    if (dummyBuffer_)
        glXDestroyPbuffer(dpy_, dummyBuffer_);
    dummyBuffer_ = 0;

    if (dpy_)
        XCloseDisplay(dpy_);
    dpy_ = 0;
}

void GlxPlatformDeferred::printGlInfo()
{
    DBG("GlxPlatform: Gl vendor: %1", glGetString(GL_VENDOR));
    DBG("GlxPlatform: Gl renderer: %1", glGetString(GL_RENDERER));
    DBG("GlxPlatform: Gl version: %1", glGetString(GL_VERSION));
    DBG("GlxPlatform: GLSL version: %1", glGetString(
                GL_SHADING_LANGUAGE_VERSION));
    //DBG("GlManager: Gl extensions: %1", glGetString(GL_EXTENSIONS));

    int major;
    int minor;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);

    DBG("GlxPlatform: Gl version: %1.%2", major, minor);

    int samples;
    glGetIntegerv(GL_SAMPLE_BUFFERS, &samples);
    DBG("GlxPlatform: samples: %1", samples);

    int textureSize;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &textureSize);
    DBG("GlxPlatform: Maximum texture size: %1x%2", textureSize, textureSize);

    int textureUnits;
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &textureUnits);
    DBG("GlxPlatform: Maximum texture units: %1", textureUnits);
    textureUnits = 0;
    glGetIntegerv(GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS, &textureUnits);
    DBG("GlxPlatform: Maximum vertex texture units: %1", textureUnits);
}

GlxPlatform::GlxPlatform(btl::RunLoop& loop) :
    GlPlatform(loop),
    deferred_(new GlxPlatformDeferred(*this))
{
    int numReturned;

    try
    {
        if (!XSupportsLocale())
            throw std::runtime_error("X server doesn't support locale");

        if (XSetLocaleModifiers("@im=none") == NULL)
            throw std::runtime_error("Unable to set input method to none");

        d()->dpy_ = XOpenDisplay(0);
        if (!d()->dpy_)
            throw std::runtime_error("Unable to open X display");

        int eventBaseReturn = 0;
        int errorBaseReturn = 0;
        int majorVersionReturn = 0;
        int minorVersionReturn = 0;
        if (XSyncQueryExtension(d()->dpy_, &eventBaseReturn, &errorBaseReturn)
                && XSyncInitialize(d()->dpy_, &majorVersionReturn,
                        &minorVersionReturn))
        {
            DBG("GlxPlatform: XSync enabled, ver: %1.%2", majorVersionReturn,
                    minorVersionReturn);

            d()->xsync_ = true;
        }

        glXCreateContextAttribsARB = (glXCreateContextAttribsArbProc)
           glXGetProcAddressARB((GLubyte const*) "glXCreateContextAttribsARB");

        char const* extensions = glXQueryExtensionsString(d()->dpy_,
                DefaultScreen(d()->dpy_));
        if (extensions && std::strstr(extensions, "GLX_OML_sync_control"))
        {
            d()->getMscRate_ = (glXGetMscRateOmlProc) glXGetProcAddressARB(
                    (GLubyte const*) "glXGetMscRateOML");
        }

        if (extensions && std::strstr(extensions, "GLX_EXT_swap_control"))
        {
            d()->swapInterval_ = (PFNGLXSWAPINTERVALEXTPROC)
                glXGetProcAddressARB((GLubyte const*) "glXSwapIntervalEXT");
            d()->swapControlTear_ = d()->swapInterval_
                && std::strstr(extensions, "GLX_EXT_swap_control_tear");
        }

        d()->configs_ = glXChooseFBConfig(d()->dpy_, DefaultScreen(d()->dpy_),
                doubleBufferAttributes, &numReturned);
        d()->configCount_ = numReturned;
        if(!d()->configs_)
            throw std::runtime_error("Unable to configure glX");

        d()->dummyBuffer_ = glXCreatePbuffer(d()->dpy_, d()->configs_[0],
                dummyBufferAttributes);
        if (!d()->dummyBuffer_)
            throw std::runtime_error("Unable to create Pbuffer");
    }
    catch (...)
    {
        if (d()->configs_)
            XFree(d()->configs_);

        delete deferred_;
        throw;
    }
}

GlxPlatform::~GlxPlatform()
{
    delete deferred_;
}

Display* GlxPlatform::getDisplay()
{
    return d()->dpy_;
}

GlxPlatform::Lock GlxPlatform::lockX()
{
    ZoneScoped;
    return GlxPlatform::Lock(d()->mutex_);
}

std::vector<XEvent> GlxPlatform::getEvents(Lock const&)
{
    size_t count = XPending(d()->dpy_);
    std::vector<XEvent> events;

    // Read all events from X
    for (size_t i = 0; i < count; ++i)
    {
        events.push_back(XEvent());
        XNextEvent(d()->dpy_, &events.back());
    }

    return events;
}

float GlxPlatform::getScalingFactor() const
{
    char* factor = getenv("ASE_SCALING_FACTOR");

    if (!factor)
        return 2.0f;

    return static_cast<float>(std::max(0.25, atof(factor)));
}

inline std::optional<std::chrono::microseconds> minTime(
        std::optional<std::chrono::microseconds> const& l,
        std::optional<std::chrono::microseconds> const& r)
{
    if (l.has_value() && r.has_value())
        return std::min(*l, *r);
    else if (r.has_value())
        return r;
    else
        return l;
}

Window GlxPlatform::makeWindow(RenderContext& context, Vector2i size,
        bool headless)
{
    if (headless)
    {
        auto window = std::make_shared<OffscreenWindow>(*this, context, size);

        {
            auto lock = lockX();
            d()->renderWindows_.push_back(window);
        }

        return Window(std::move(window));
    }

    auto window = std::make_shared<GlxWindow>(*this, context, size,
            getScalingFactor());

    {
        auto lock = lockX();
        d()->windows_.push_back(window);
        d()->renderWindows_.push_back(window);
    }

    return Window(std::move(window));
}

void GlxPlatform::handleEvents()
{
    ZoneScoped;

    std::vector<XEvent> events;
    std::vector<std::shared_ptr<GlxWindow>> windows;

    {
        Lock lock(lockX());
        events = getEvents(lock);
        windows.reserve(d()->windows_.size());

        bool needClean = false;
        for (std::weak_ptr<GlxWindow>& window : d()->windows_)
        {
            auto w = window.lock();
            if (w)
                windows.push_back(window.lock());
            else
                needClean = true;
        }

        if (needClean)
        {
            d()->windows_.erase(
                    std::remove_if(
                        d()->windows_.begin(),
                        d()->windows_.end(),
                        [](auto& w) { return w.expired(); }
                        ),
                    d()->windows_.end()
                    );
        }

        d()->renderWindows_.erase(
                std::remove_if(
                    d()->renderWindows_.begin(),
                    d()->renderWindows_.end(),
                    [](auto& w) { return w.expired(); }
                    ),
                d()->renderWindows_.end()
                );
    }

    for (std::shared_ptr<GlxWindow>& window : windows)
        window->handleEvents(events);
}

RenderContext GlxPlatform::makeRenderContext()
{
    return RenderContext(std::make_shared<GlxRenderContext>(*this));
}

PlatformBase::DisplayTiming GlxPlatform::displayTiming()
{
    auto now = std::chrono::steady_clock::now();
    if (d()->getMscRate_
            && (!d()->periodReadAt_
                || now - *d()->periodReadAt_ >= kPeriodAge))
    {
        d()->periodReadAt_ = now;

        // Declared before the lock, so a window released here is destroyed
        // after the lock, which its destructor takes.
        std::vector<std::shared_ptr<GlxWindow>> windows;
        std::optional<std::chrono::microseconds> fastest;
        auto lock = lockX();
        for (auto const& weakWindow : d()->windows_)
        {
            auto window = weakWindow.lock();
            if (!window || !window->getGlxWindowId())
                continue;

            windows.push_back(window);

            int32_t numerator = 0;
            int32_t denominator = 0;
            if (d()->getMscRate_(d()->dpy_,
                        window->getGlxWindowId(),
                        &numerator,
                        &denominator)
                    && numerator > 0 && denominator > 0)
            {
                auto period = std::chrono::microseconds(
                        int64_t(1000000) * denominator / numerator);
                if (period.count() > 0 && (!fastest || period < *fastest))
                    fastest = period;
            }
        }

        d()->period_ = fastest;
    }

    DisplayTiming timing;
    if (d()->period_)
        timing.period = *d()->period_;

    return timing;
}

btl::NativeHandle GlxPlatform::wakeSource()
{
    // Wake the loop on X input; the loop drains it through handleEvents().
    return btl::fromFd(ConnectionNumber(d()->dpy_));
}

std::vector<std::weak_ptr<WindowBase>>& GlxPlatform::getRenderWindows()
{
    // Each window carries its own context and backpressure now, so the loop
    // drives the render list without a context of its own.
    return d()->renderWindows_;
}

GLXContext createNewGlContext(Display* display, GLXContext sharedContext,
        GLXFBConfig& config, int* contextAttribs)
{
    GLXContext context = 0;

    ctxErrorOccurred = false;
    int (*oldHandler)(Display*, XErrorEvent*) =
        XSetErrorHandler(&ctxErrorHandler);

    context = glXCreateContextAttribsARB(display, config,
            sharedContext, True, contextAttribs);

    XSetErrorHandler(oldHandler);

    return context;
}

GLXContext GlxPlatform::createGlxContext(GlxPlatform::Lock const& /*lock*/)
{
    static int contextAttribsGl3[] =
    {
        GLX_CONTEXT_MAJOR_VERSION_ARB, 3,
        GLX_CONTEXT_MINOR_VERSION_ARB, 3,
        GLX_CONTEXT_PROFILE_MASK_ARB, GLX_CONTEXT_CORE_PROFILE_BIT_ARB,
        //GLX_CONTEXT_FLAGS_ARB, GLX_CONTEXT_DEBUG_BIT_ARB,
        None
    };

    static int contextAttribsGl4[] =
    {
        GLX_CONTEXT_MAJOR_VERSION_ARB, 4,
        GLX_CONTEXT_MINOR_VERSION_ARB, 0,
        GLX_CONTEXT_PROFILE_MASK_ARB, GLX_CONTEXT_CORE_PROFILE_BIT_ARB,
        //GLX_CONTEXT_FLAGS_ARB, GLX_CONTEXT_DEBUG_BIT_ARB,
        None
    };

    GLXContext context = 0;
    GLXContext sharedContext = 0;
    if (!d()->glxContexts_.empty())
        sharedContext = *d()->glxContexts_.begin();

    if (d()->gl4Enabled_)
    {
        context = createNewGlContext(d()->dpy_, sharedContext, d()->configs_[0],
                contextAttribsGl4);

        if (!context)
        {
            d()->gl4Enabled_ = false;
            DBG("GlxPlatform: Failed to create OpenGl 4.0 context");
        }
        else if (d()->glxContexts_.empty())
            DBG("GlxPlatform: OpenGl 4.0 enabled");
    }

    if (!d()->gl4Enabled_ && d()->gl3Enabled_)
    {
        context = createNewGlContext(d()->dpy_, sharedContext, d()->configs_[0],
                contextAttribsGl3);

        if (!context)
        {
            d()->gl3Enabled_ = false;
            DBG("GlxPlatform: Failed to create OpenGl 3.0 context");
        }
        else if (d()->glxContexts_.empty())
            DBG("GlxPlatform: OpenGl 3.3 enabled");
    }

    if (!d()->gl4Enabled_ && !d()->gl3Enabled_)
    {
        // Create OpenGl 2.0 context
        context = glXCreateNewContext(d()->dpy_, d()->configs_[0],
                GLX_RGBA_TYPE, sharedContext, True);
        if (context && d()->glxContexts_.empty())
            DBG("GlxPlatform: OpenGl 2.0 enabled");
    }

    if (!context)
        throw std::runtime_error("GlxPlatform: Unable to create OpenGl context");

    try
    {
        d()->glxContexts_.insert(context);
    }
    catch (...)
    {
        glXDestroyContext(d()->dpy_, context);
        DBG("GlxPlatform: Out of memory");
        throw;
    }

    return context;
}

void GlxPlatform::destroyGlxContext(GlxPlatform::Lock const& /*lock*/,
        GLXContext context)
{
    auto i = d()->glxContexts_.find(context);
    if (i == d()->glxContexts_.end())
    {
        DBG("GlxPlatform: Trying to destroy unknown GLXContext");
        throw std::runtime_error("GlxPlatform: Trying to destroy unknown "
                "GLXContext");
    }
    d()->glxContexts_.erase(i);

    glXDestroyContext(d()->dpy_, context);
    DBG("GlxPlatform: Destroyed context %1", context);
}

void GlxPlatform::makeGlxContextCurrent(Dispatched,
        GlxPlatform::Lock const& /*lock*/, GLXContext context,
        GLXDrawable drawable)
{
    ZoneScoped;
    if (!drawable && context)
        drawable = d()->dummyBuffer_;

    glXMakeContextCurrent(d()->dpy_, drawable, drawable, context);
}

void GlxPlatform::swapGlxBuffers(Dispatched, Lock const& /*lock*/,
        GLXDrawable drawable)
{
    ZoneScoped;
    glXSwapBuffers(d()->dpy_, drawable);
}

int GlxPlatform::glxSwapInterval(bool tearingAllowed) const
{
    return tearingAllowed && d()->swapControlTear_ ? -1 : 1;
}

void GlxPlatform::setGlxSwapInterval(Dispatched,
        Lock const& /*lock*/,
        GLXDrawable drawable,
        int interval)
{
    if (d()->swapInterval_)
        d()->swapInterval_(d()->dpy_, drawable, interval);
}

void printConfig(Display* dpy, GLXFBConfig& config)
{
    int result = 0;

    glXGetFBConfigAttrib(dpy, config, GLX_FBCONFIG_ID, &result);
    DBG("\tId: %1", result);

    glXGetFBConfigAttrib(dpy, config, GLX_RED_SIZE, &result);
    DBG("\tRed size: %1", result);

    glXGetFBConfigAttrib(dpy, config, GLX_GREEN_SIZE, &result);
    DBG("\tGreen size: %1", result);

    glXGetFBConfigAttrib(dpy, config, GLX_BLUE_SIZE, &result);
    DBG("\tBlue size: %1", result);

    glXGetFBConfigAttrib(dpy, config, GLX_DEPTH_SIZE, &result);
    DBG("\tDepth size: %1", result);

    glXGetFBConfigAttrib(dpy, config, GLX_SAMPLES, &result);
    DBG("\tSamples: %1", result);

#ifdef GL_EXT_framebuffer_sRGB
    glXGetFBConfigAttrib(dpy, config, GLX_FRAMEBUFFER_SRGB_CAPABLE_EXT, &result);
    DBG("\tSrgb: %1", result ? "true" : "false");
#endif
}

GLXFBConfig GlxPlatform::getGlxFbConfig() const
{
    size_t best = 0;
    int samples;
    int bestSamples = 0;
    int hasSrgb = 0;
    bool bestHasSrgb = false;

    for (size_t i = 0; i < d()->configCount_; ++i)
    {
        glXGetFBConfigAttrib(d()->dpy_, d()->configs_[i], GLX_SAMPLES,
                &samples);
#ifdef GL_EXT_framebuffer_sRGB
        glXGetFBConfigAttrib(d()->dpy_, d()->configs_[i],
                GLX_FRAMEBUFFER_SRGB_CAPABLE_EXT, &hasSrgb);
#endif
        //printConfig(d()->dpy_, d()->configs_[i]);

        if (bestHasSrgb && !hasSrgb)
            continue;

        if (bestHasSrgb == hasSrgb && bestSamples >= samples)
            continue;

        best = i;
        bestSamples = samples;
        bestHasSrgb = hasSrgb;
    }

    //DBG("GlxPlatform: selected config:");
    //printConfig(d()->dpy_, d()->configs_[best]);

    return d()->configs_[best];
}

} // namespace

