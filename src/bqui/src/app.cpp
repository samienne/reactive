// std::getenv is portable and read-only here; silence MSVC's _dupenv_s nudge.
#define _CRT_SECURE_NO_WARNINGS

#include "bqui/app.h"

#include "bqui/window.h"
#include "bqui/modifier/background.h"

#include "bqui/remote/remotedriver.h"
#include "bqui/remote/transport.h"

#include "remote/windowadapter.h"

#include "debug.h"
#include "windowdata.h"
#include "windowbridge.h"
#include "apptestsupport.h"

#include <bq/signal/input.h>
#include <bq/signal/updateresult.h>
#include <bq/signal/signalcontext.h>
#include <bq/signal/sharedvector.h>

#include <avg/rendertree.h>
#include <avg/rendertree/snapshot.h>
#include <avg/painter.h>
#include <avg/rendering.h>

#include <ase/renderqueue.h>
#include <ase/commandbuffer.h>
#include <ase/window.h>
#include <ase/keyevent.h>
#include <ase/pointerbuttonevent.h>
#include <ase/rendercontext.h>
#include <ase/platform.h>
#include <ase/dummyplatform.h>

#include <btl/runloop.h>
#include <btl/future/promise.h>
#include <btl/future/future.h>
#include <btl/future/futurecontrol.h>

#include <pmr/unsynchronized_pool_resource.h>
#include <pmr/new_delete_resource.h>

#include <tracy/Tracy.hpp>

#include <algorithm>
#include <chrono>
#include <functional>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <unordered_map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace bqui
{

namespace
{
    bool envFlag(char const* name)
    {
        char const* value = std::getenv(name);
        return value && value[0] != '\0' && std::strcmp(value, "0") != 0;
    }

    bool envEquals(char const* name, char const* expected)
    {
        char const* value = std::getenv(name);
        return value && std::strcmp(value, expected) == 0;
    }

    bool wantsHeadlessEnv()
    {
        return envFlag("REACTIVE_HEADLESS");
    }

    bool wantsDummyPlatformEnv()
    {
        return envEquals("REACTIVE_PLATFORM", "dummy");
    }

    std::string remoteEndpointEnv()
    {
        char const* value = std::getenv("REACTIVE_REMOTE_ENDPOINT");
        return value ? std::string(value) : std::string();
    }

    // Drives one explicit frame per loop turn: each invocation steps once and
    // re-posts a copy of itself, so the loop drains between frames and stops
    // when the count is exhausted or the app signals exit. Holds the pause
    // across the whole chain so the loop's own real-time tick never
    // interleaves. Posting a copy (not a self-reference) keeps it cycle-free.
    struct FrameStepChain
    {
        std::shared_ptr<ase::PauseToken> token;
        std::shared_ptr<std::size_t> remaining;
        std::chrono::microseconds dt;

        void operator()(btl::RunLoop::Controller& controller) const
        {
            if (*remaining == 0 || !token->step(dt))
            {
                controller.stop();
                return;
            }
            --*remaining;
            controller.post(*this);
        }
    };
} // anonymous namespace

class BQUI_EXPORT AppDeferred :
    public std::enable_shared_from_this<AppDeferred>
{
public:
    AppDeferred()
    {
        TracyAppInfo("Reactive application", 20);
    }

    /** @brief Removes the window with this id from the collection.
     *
     * Thread-safe, a no-op if the id is absent. The impl is torn down by the run
     * loop's next sync, not here, because an OS window is released on the app
     * thread.
     */
    void removeWindow(btl::UniqueId id);

    void wakeLoop();

    std::vector<Window> getWindows() const
    {
        return *windows_.read();
    }

    bq::signal::SharedVector<Window> windows_;

    std::mutex pendingMutex_;
    std::vector<std::pair<Window, widget::AnyWidget>> pendingMounts_;

    ase::Platform* runningPlatform_ = nullptr;

    std::vector<btl::shared<WindowBridge>> windowBridges_;

    std::optional<ase::Platform> platformOverride_;
    std::optional<bool> headlessOverride_;
    std::optional<std::string> remoteEndpointOverride_;
};

// Releases the app's impls, whatever ends the run. Each impl co-owns its ase
// window -> render context -> platform, so a leftover impl would keep the whole
// backend alive past this call.
struct ImplScope
{
    ~ImplScope()
    {
        // finish() before clear(): a window's queued present lambda holds the
        // last strong ref to it, so releasing the window with a swap still
        // pending would run its destructor on the render thread, not this one.
        queue.finish();
        app.windowBridges_.clear();
    }

    AppDeferred& app;
    ase::RenderQueue& queue;
};

void WindowData::close() const
{
    std::shared_ptr<AppDeferred> app;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        app = app_.lock();
    }

    if (app)
        app->removeWindow(id_);
}

void AppDeferred::removeWindow(btl::UniqueId id)
{
    {
        auto handle = windows_.read();

        auto found = std::find_if(handle->begin(), handle->end(),
                [id](Window const& window)
                {
                    return window.getId() == id;
                });

        if (found == handle->end())
            return;
    }

    std::vector<Window> departing;

    {
        auto handle = windows_.write();

        auto departed = std::stable_partition(handle->begin(), handle->end(),
                [id](Window const& window)
                {
                    return window.getId() != id;
                });

        departing.insert(departing.end(),
                std::make_move_iterator(departed),
                std::make_move_iterator(handle->end()));

        handle->erase(departed, handle->end());
    }

    for (auto const& window : departing)
        window.data()->clearApp();

    wakeLoop();
}

void AppDeferred::wakeLoop()
{
    std::lock_guard<std::mutex> lock(pendingMutex_);
    if (runningPlatform_)
        runningPlatform_->requestFrame();
}

App::App() :
    deferred_(std::make_shared<AppDeferred>())
{
}

App& App::addWindow(Window window, widget::AnyWidget widget)
{
    {
        auto handle = d()->windows_.write();

        bool alreadyOpen = std::any_of(handle->begin(), handle->end(),
                [&](Window const& w) { return w.getId() == window.getId(); });

        if (alreadyOpen)
        {
            throw std::invalid_argument("App: this window is already open. A "
                    "window and its copies are one window, and one window "
                    "cannot be opened twice.");
        }

        if (window.data()->hasApp())
        {
            throw std::invalid_argument("App: this window is open in another "
                    "app. A window belongs to one app, because close() has to "
                    "know which app to leave.");
        }

        window.data()->setApp(d()->weak_from_this());

        handle->push_back(window);
    }

    {
        std::lock_guard<std::mutex> lock(d()->pendingMutex_);
        d()->pendingMounts_.emplace_back(std::move(window), std::move(widget));
    }

    d()->wakeLoop();

    return *this;
}

App& App::headless(bool headless)
{
    d()->headlessOverride_ = headless;
    return *this;
}

App& App::platform(ase::Platform platform)
{
    d()->platformOverride_ = std::move(platform);
    return *this;
}

App& App::setRemoteEndpoint(std::string endpoint)
{
    d()->remoteEndpointOverride_ = std::move(endpoint);
    return *this;
}

void App::removeWindow(btl::UniqueId id)
{
    d()->removeWindow(id);
}

std::vector<Window> App::getWindows() const
{
    return d()->getWindows();
}

bq::signal::AnySignal<std::vector<Window>> App::getWindowsSignal() const
{
    return d()->windows_.signal();
}

int App::run(bq::signal::AnySignal<bool> running)
{
    return runUntil(std::move(running));
}

int App::run()
{
    return runUntil(getWindowsSignal().map(
                [](std::vector<Window> const& windows)
                {
                    return !windows.empty();
                }));
}

int App::runUntil(bq::signal::AnySignal<bool> running)
{
    bool headless = d()->headlessOverride_.value_or(wantsHeadlessEnv());

    bool useDummyEnv = !d()->platformOverride_ && wantsDummyPlatformEnv();

    std::optional<btl::RunLoop> ownedLoop;

    ase::Platform inner = [&]() -> ase::Platform
    {
        if (d()->platformOverride_)
            return *d()->platformOverride_;

        ownedLoop.emplace(btl::RunLoop::DefaultTag{});
        return useDummyEnv ? ase::makeDummyPlatform(*ownedLoop)
                           : ase::makeDefaultPlatform(*ownedLoop);
    }();

    std::string remoteEndpoint =
        d()->remoteEndpointOverride_.value_or(remoteEndpointEnv());

    ase::Platform platform = std::move(inner);

    // Declared after `platform` so runningPlatform_ is nulled under the lock
    // before the platform is destroyed.
    struct PlatformScope
    {
        ~PlatformScope()
        {
            std::lock_guard<std::mutex> lock(app.pendingMutex_);
            app.runningPlatform_ = nullptr;
        }
        AppDeferred& app;
    } platformScope { *d() };

    {
        std::lock_guard<std::mutex> lock(d()->pendingMutex_);
        d()->runningPlatform_ = &platform;
    }

    ase::RenderContext context = platform.makeRenderContext();

    auto mainQueue = context.getMainRenderQueue();

    ImplScope implScope { *d(), mainQueue };

    auto runningContext = bq::signal::makeSignalContext(std::move(running));

    runningContext.observe([this] { d()->wakeLoop(); });

    auto sync = [&]()
    {
        std::vector<std::pair<Window, widget::AnyWidget>> pending;
        {
            std::lock_guard<std::mutex> lock(d()->pendingMutex_);
            pending.swap(d()->pendingMounts_);
        }

        std::vector<Window> windows = d()->getWindows();

        std::vector<btl::shared<WindowBridge>> next;
        next.reserve(windows.size());

        std::vector<btl::shared<WindowBridge>> departing;

        auto isPending = [&](auto begin, btl::UniqueId id)
        {
            return std::any_of(begin, pending.end(),
                    [&](std::pair<Window, widget::AnyWidget> const& mount)
                    {
                        return mount.first.getId() == id;
                    });
        };

        // addWindow rejects an open window, so a pending mount for a mounted
        // id means the window was closed and re-added: its old impl departs.
        for (auto& impl : d()->windowBridges_)
        {
            bool present = std::any_of(windows.begin(), windows.end(),
                    [&](Window const& w) { return w.getId() == impl->getId(); });

            if (present && !isPending(pending.begin(), impl->getId()))
                next.push_back(std::move(impl));
            else
                departing.push_back(std::move(impl));
        }

        for (auto mount = pending.begin(); mount != pending.end(); ++mount)
        {
            btl::UniqueId id = mount->first.getId();

            bool present = std::any_of(windows.begin(), windows.end(),
                    [&](Window const& w) { return w.getId() == id; });

            if (present && !isPending(std::next(mount), id))
            {
                next.push_back(std::make_shared<WindowBridge>(platform, context,
                            std::move(mount->first), std::move(mount->second),
                            headless));
            }
        }

        if (!departing.empty())
            mainQueue.finish();

        d()->windowBridges_.swap(next);
        departing.clear();
    };

    sync();

    std::chrono::steady_clock clock;
    auto startTime = clock.now();

    DBG("Reactive running...");

    auto frameCallback = [&](ase::Frame const& aseFrame) -> bool
    {
        bq::signal::FrameInfo frame{ getNextFrameId(), aseFrame.dt };

        runningContext.update(frame);

        sync();

        return runningContext.evaluate<0>().get<0>();
    };

    std::vector<remote::WindowAdapter> adapters;
    std::unique_ptr<remote::Transport> transport;
    std::optional<remote::RemoteDriver> driver;

    if (!remoteEndpoint.empty())
    {
        transport = remote::connect(remoteEndpoint);

        remote::RemoteApp remoteApp;
        remoteApp.sync = [&] { sync(); };
        remoteApp.liveWindows = [this, &adapters]() -> remote::RemoteWindows
        {
            adapters.clear();
            adapters.reserve(d()->windowBridges_.size());
            for (auto& impl : d()->windowBridges_)
                adapters.emplace_back(*impl);

            return remote::RemoteWindows(adapters.begin(), adapters.end());
        };

        driver.emplace(platform.runLoop(), *transport, std::move(remoteApp),
                platform.pause());
    }

    platform.run(frameCallback);

    driver.reset();
    transport.reset();

    DBG("Shutting down...");

    auto endTime = clock.now();
    std::chrono::duration<double> time = endTime - startTime;

    for (auto const& impl : d()->windowBridges_)
    {
        DBG("Window \"%1\" had FPS of %2.", impl->getTitle(),
                (double)impl->getFrames() / time.count());
    }

    return 0;
}

AnimationGuard App::withAnimation(avg::AnimationOptions options)
{
    return AnimationGuard(*d(), std::move(options));
}

namespace
{
    bool findSnapshotText(avg::SnapshotNode const& node,
            std::string const& caption, ase::Vector2f& out)
    {
        for (auto const& t : node.text)
        {
            if (t.text == caption)
            {
                out = t.obb.getCenter();
                return true;
            }
        }

        for (auto const& child : node.children)
            if (findSnapshotText(child, caption, out))
                return true;

        return false;
    }
} // namespace

std::size_t test::WindowInput::count(App const& app)
{
    return app.d()->windowBridges_.size();
}

bool test::WindowInput::findText(App const& app, std::size_t index,
        std::string const& caption, float& outX, float& outY)
{
    if (index >= app.d()->windowBridges_.size())
        return false;

    avg::Snapshot snap = app.d()->windowBridges_[index]->snapshot();
    if (!snap.root)
        return false;

    ase::Vector2f center;
    if (!findSnapshotText(*snap.root, caption, center))
        return false;

    outX = center[0];
    outY = center[1];
    return true;
}

void test::WindowInput::injectClick(App& app, std::size_t index, float x,
        float y)
{
    if (index >= app.d()->windowBridges_.size())
        return;

    auto& impl = app.d()->windowBridges_[index];
    ase::Vector2f pos(x, y);
    impl->injectPointerButton(0, 1, pos, ase::ButtonState::down);
    impl->injectPointerButton(0, 1, pos, ase::ButtonState::up);
}

avg::Vector2f test::WindowInput::windowSize(App const& app,
        std::size_t index)
{
    return app.d()->windowBridges_.at(index)->getWindowSize();
}

avg::Vector2f test::WindowInput::layoutSize(App const& app,
        std::size_t index)
{
    return app.d()->windowBridges_.at(index)->getLayoutSize();
}

int test::FrameDriver::run(App& app, btl::RunLoop& loop, std::size_t frames,
        std::chrono::microseconds dt)
{
    // pause()/step()/stop() run on the loop thread; posting ahead of run()
    // lands the chain there once runningPlatform_ is set and stepFrame is
    // bound.
    loop.post([&app, frames, dt](btl::RunLoop::Controller& controller)
        {
            FrameStepChain chain{
                std::make_shared<ase::PauseToken>(
                        app.d()->runningPlatform_->pause()),
                std::make_shared<std::size_t>(frames),
                dt };
            controller.post(chain);
        });

    return app.run();
}

std::uint64_t test::FrameDriver::windowFrames(App const& app,
        std::size_t index)
{
    return app.d()->windowBridges_.at(index)->getFrames();
}

AnimationGuard::AnimationGuard(AppDeferred& app,
        std::optional<avg::AnimationOptions> options) :
    app_(&app),
    options_(options)
{
    for (auto& impl : app_->windowBridges_)
    {
        impl->makeTransaction(
                std::chrono::milliseconds(0),
                std::nullopt
                );
    }
}

AnimationGuard::~AnimationGuard()
{
    if (!app_)
        return;

    for (auto& impl : app_->windowBridges_)
    {
        impl->makeTransaction(
                std::chrono::milliseconds(0),
                options_
                );
    }
}

App app()
{
    static App application;

    return application;
}

}
