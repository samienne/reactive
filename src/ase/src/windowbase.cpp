#include "windowbase.h"

#include "rendercontext.h"
#include "renderqueue.h"
#include "commandbuffer.h"
#include "fence.h"

#include <tracy/Tracy.hpp>

#include <btl/future/future.h>

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <vector>

namespace ase
{

namespace
{
    // Frames a window may have queued on the GPU at once.
    constexpr std::size_t kFrameBudget = 2;
} // namespace

WindowBase::WindowBase(RenderContext& context, Vector2i size,
        float scalingFactor) :
    genericWindow_(size, scalingFactor),
    context_(context.getSharedImpl())
{
}

RenderContext& WindowBase::getRenderContext()
{
    return context_;
}

std::optional<std::chrono::microseconds>
WindowBase::nextFrameTime() const
{
    return genericWindow_.nextFrameTime();
}

std::chrono::microseconds WindowBase::lastFrameTime() const
{
    return genericWindow_.lastFrameTime();
}

bool WindowBase::canAcquire() const
{
    auto pending = std::count_if(inFlight_.begin(), inFlight_.end(),
            [](Fence const& fence) { return !fence.isSignaled(); });

    return static_cast<std::size_t>(pending) < kFrameBudget;
}

bool WindowBase::waitForSlot(std::chrono::steady_clock::time_point deadline)
{
    ZoneScopedN("waitForSlot");

    struct Freed
    {
        std::mutex mutex;
        std::condition_variable changed;
    };

    auto freed = std::make_shared<Freed>();

    std::vector<btl::future::Future<>> waits;
    for (auto& fence : inFlight_)
    {
        waits.push_back(fence.whenSignaled().then([freed]
            {
                // Taking the lock orders the signal against the waiter's
                // predicate check, so the notify cannot fall between them.
                {
                    std::lock_guard<std::mutex> lock(freed->mutex);
                }
                freed->changed.notify_all();
            }));
    }

    std::unique_lock<std::mutex> lock(freed->mutex);
    return freed->changed.wait_until(lock, deadline,
            [this] { return canAcquire(); });
}

void WindowBase::submitFrameFence()
{
    ZoneScopedN("submitFrameFence");

    CommandBuffer commandBuffer;
    Fence fence = commandBuffer.pushFence();
    context_.getMainRenderQueue().submit(std::move(commandBuffer));

    inFlight_.erase(std::remove_if(inFlight_.begin(), inFlight_.end(),
                [](Fence const& done) { return done.isSignaled(); }),
            inFlight_.end());
    inFlight_.push_back(std::move(fence));
}

void WindowBase::setCursor(Cursor cursor)
{
    genericWindow_.setCursor(cursor);
}

Cursor WindowBase::getCursor() const
{
    return genericWindow_.getCursor();
}

Vector2i WindowBase::getSize() const
{
    return genericWindow_.getSize();
}

float WindowBase::getScalingFactor() const
{
    return genericWindow_.getScalingFactor();
}

void WindowBase::setFrameCallback(
        std::function<std::optional<std::chrono::microseconds>(
            Frame const&)> cb)
{
    genericWindow_.setFrameCallback(std::move(cb));
}

void WindowBase::setCloseCallback(std::function<void()> func)
{
    genericWindow_.setCloseCallback(std::move(func));
}

void WindowBase::setResizeCallback(std::function<void()> func)
{
    genericWindow_.setResizeCallback(std::move(func));
}

void WindowBase::setButtonCallback(
        std::function<void(PointerButtonEvent const&)> cb)
{
    genericWindow_.setButtonCallback(std::move(cb));
}

void WindowBase::setPointerCallback(
        std::function<void(PointerMoveEvent const&)> cb)
{
    genericWindow_.setPointerCallback(std::move(cb));
}

void WindowBase::setDragCallback(
        std::function<void(PointerDragEvent const&)> cb)
{
    genericWindow_.setDragCallback(std::move(cb));
}

void WindowBase::setKeyCallback(std::function<void(KeyEvent const&)> cb)
{
    genericWindow_.setKeyCallback(std::move(cb));
}

void WindowBase::setHoverCallback(std::function<void(HoverEvent const&)> cb)
{
    genericWindow_.setHoverCallback(std::move(cb));
}

void WindowBase::setTextCallback(std::function<void(TextEvent const&)> cb)
{
    genericWindow_.setTextCallback(std::move(cb));
}

void WindowBase::injectPointerButtonEvent(unsigned int pointerIndex,
        unsigned int buttonIndex, Vector2f pos, ButtonState buttonState)
{
    genericWindow_.injectPointerButtonEvent(pointerIndex, buttonIndex, pos,
            buttonState);
}

void WindowBase::injectPointerMoveEvent(unsigned int pointerIndex,
        Vector2f pos)
{
    genericWindow_.injectPointerMoveEvent(pointerIndex, pos);
}

void WindowBase::injectHoverEvent(unsigned int pointerIndex, Vector2f pos,
        bool state)
{
    genericWindow_.injectHoverEvent(pointerIndex, pos, state);
}

void WindowBase::injectKeyEvent(KeyState keyState, KeyCode keyCode,
        uint32_t modifiers, std::string text)
{
    genericWindow_.injectKeyEvent(keyState, keyCode, modifiers,
            std::move(text));
}

void WindowBase::injectTextEvent(std::string text)
{
    genericWindow_.injectTextEvent(std::move(text));
}

} // namespace ase
