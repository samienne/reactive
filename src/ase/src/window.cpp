#include "window.h"

#include "windowimpl.h"
#include "rendercontext.h"
#include "renderqueue.h"

namespace ase
{

Window::Window(std::shared_ptr<WindowImpl>&& impl) :
    deferred_(std::move(impl))
{
}

Window::~Window()
{
}

void Window::setVisible(bool value)
{
    if (d())
        d()->setVisible(value);
}

bool Window::isVisible() const
{
    if (!d())
        return false;

    return d()->isVisible();
}

void Window::setTitle(std::string title)
{
    if (d())
        d()->setTitle(std::move(title));
}

std::string const& Window::getTitle() const
{
    if (!d())
    {
        static std::string s("");
        return s;
    }

    return d()->getTitle();
}

void Window::setCursor(Cursor cursor)
{
    if (d())
        d()->setCursor(cursor);
}

Cursor Window::getCursor() const
{
    if (!d())
        return Cursor();

    return d()->getCursor();
}

void Window::setTearingAllowed(bool value)
{
    if (d())
        d()->setTearingAllowed(value);
}

bool Window::isTearingAllowed() const
{
    if (!d())
        return false;

    return d()->isTearingAllowed();
}

Vector2i Window::getSize() const
{
    return d()->getSize();
}

Vector2i Window::getScaledSize() const
{
    auto size = getSize();
    float scalingFactor = getScalingFactor();

    return Vector2i(
            size[0] * scalingFactor,
            size[1] * scalingFactor
            );
}

float Window::getScalingFactor() const
{
    return d()->getScalingFactor();
}

Framebuffer& Window::getDefaultFramebuffer()
{
    return d()->getDefaultFramebuffer();
}

RenderContext& Window::getRenderContext()
{
    return d()->getRenderContext();
}

RenderQueue Window::getMainRenderQueue()
{
    return d()->getRenderContext().getMainRenderQueue();
}

void Window::requestFrame()
{
    d()->requestFrame();
}

bool Window::isSuspended() const
{
    return d()->isSuspended();
}

PresentStatus Window::present()
{
    return d()->present();
}

WindowImpl* Window::getImplOfType(std::type_index type)
{
    return d()->getImplOfType(type);
}

void Window::setFrameCallback(
        std::function<std::optional<std::chrono::microseconds>(Frame const&)> func)
{
    d()->setFrameCallback(std::move(func));
}

void Window::setCloseCallback(std::function<void()> func)
{
    d()->setCloseCallback(std::move(func));
}

void Window::setSuspendedCallback(std::function<void(bool)> func)
{
    d()->setSuspendedCallback(std::move(func));
}

void Window::setResizeCallback(std::function<void()> func)
{
    d()->setResizeCallback(std::move(func));
}

void Window::setButtonCallback(
        std::function<void(PointerButtonEvent const&)> cb)
{
    d()->setButtonCallback(std::move(cb));
}

void Window::setPointerCallback(
        std::function<void(PointerMoveEvent const&)> cb)
{
    d()->setPointerCallback(std::move(cb));
}

void Window::setDragCallback(
        std::function<void(PointerDragEvent const&)> cb)
{
    d()->setDragCallback(std::move(cb));
}

void Window::setKeyCallback(std::function<void(KeyEvent const&)> cb)
{
    d()->setKeyCallback(std::move(cb));
}

void Window::setHoverCallback(std::function<void(HoverEvent const&)> cb)
{
    d()->setHoverCallback(std::move(cb));
}

void Window::setTextCallback(std::function<void(TextEvent const&)> cb)
{
    d()->setTextCallback(std::move(cb));
}

void Window::injectPointerButtonEvent(unsigned int pointerIndex,
        unsigned int buttonIndex, Vector2f pos, ButtonState buttonState)
{
    d()->injectPointerButtonEvent(pointerIndex, buttonIndex, pos, buttonState);
}

void Window::injectPointerMoveEvent(unsigned int pointerIndex, Vector2f pos)
{
    d()->injectPointerMoveEvent(pointerIndex, pos);
}

void Window::injectHoverEvent(unsigned int pointerIndex, Vector2f pos,
        bool state)
{
    d()->injectHoverEvent(pointerIndex, pos, state);
}

void Window::injectKeyEvent(KeyState keyState, KeyCode keyCode,
        uint32_t modifiers, std::string text)
{
    d()->injectKeyEvent(keyState, keyCode, modifiers, std::move(text));
}

void Window::injectTextEvent(std::string text)
{
    d()->injectTextEvent(std::move(text));
}

} // namespace

