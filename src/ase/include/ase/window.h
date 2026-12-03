#pragma once

#include "cursor.h"
#include "textevent.h"
#include "keyevent.h"
#include "hoverevent.h"
#include "pointerdragevent.h"
#include "pointermoveevent.h"
#include "pointerbuttonevent.h"
#include "asevisibility.h"
#include "framebuffer.h"
#include "presentstatus.h"
#include "vector.h"

#include <btl/visibility.h>

#include <cstdint>
#include <optional>
#include <chrono>
#include <string>
#include <memory>
#include <functional>
#include <typeindex>
#include <typeinfo>

namespace ase
{
    class Framebuffer;
    class WindowImpl;
    class RenderContext;
    class RenderQueue;

    /**
     * @brief A frame's time on the frame timeline.
     *
     * A window's frame counts `dt` from that window's previous frame; the
     * `Platform::run` callback's frame counts it from the previous tick.
     */
    struct Frame
    {
        std::chrono::microseconds time;
        std::chrono::microseconds dt;

        /**
         * @brief Whether the window asked for this frame in its previous
         * frame, with no idle time in between.
         *
         * Always false for the first frame and for the `Platform::run`
         * callback.
         */
        bool continuous = false;
    };

    class ASE_EXPORT Window
    {
    public:
        Window(std::shared_ptr<WindowImpl>&& impl);
        ~Window();

        Window(Window const&) = default;
        Window(Window&&) noexcept = default;

        Window& operator=(Window const&) = default;
        Window& operator=(Window&&) = default;

        void setVisible(bool value);
        bool isVisible() const;

        void setTitle(std::string title);
        std::string const& getTitle() const;

        /**
         * @brief Set the pointer shown while it is over the window's content.
         *
         * Loop thread only. The window frame keeps the system's own pointers.
         */
        void setCursor(Cursor cursor);

        /**
         * @brief The cursor last set, or the arrow if none was.
         *
         * Loop thread only.
         */
        Cursor getCursor() const;

        /**
         * @brief Allow or forbid the window's frames to tear.
         *
         * Loop thread only. A preference, not a guarantee: whether a frame
         * tears depends on the backend, the compositor and whether the window
         * is fullscreen. Takes effect from the next frame; off by default.
         */
        void setTearingAllowed(bool value);

        /**
         * @brief Whether the window allows its frames to tear.
         *
         * Loop thread only.
         */
        bool isTearingAllowed() const;

        Vector2i getSize() const;
        Vector2i getScaledSize() const;
        float getScalingFactor() const;
        Framebuffer& getDefaultFramebuffer();

        /** @brief The render context this window was created against and both
         * renders and presents through. */
        RenderContext& getRenderContext();

        /** @brief This window's main render queue -- the FIFO its draws and
         * present share. */
        RenderQueue getMainRenderQueue();

        /**
         * @brief Ask for a frame as soon as possible.
         *
         * Safe from any thread; wakes an idle platform loop on every backend.
         */
        void requestFrame();

        /**
         * @brief Whether the window cannot be presented, as while minimised.
         *
         * Loop thread only. A suspended window gets no frames; when it
         * resumes it gets one at once, which is not continuous.
         */
        bool isSuspended() const;

        /** @brief Present this window's finished frame.
         *
         * Returns immediately; GL always reports `Ok`.
         */
        PresentStatus present();

        void setFrameCallback(
                std::function<std::optional<std::chrono::microseconds>(
                    Frame const&)> func);
        void setCloseCallback(std::function<void()> func);

        /**
         * @brief Set the callback run with the new state when the window is
         * suspended or resumed.
         *
         * Runs on the loop thread.
         */
        void setSuspendedCallback(std::function<void(bool)> func);

        void setResizeCallback(std::function<void()> func);
        void setButtonCallback(
                std::function<void(PointerButtonEvent const&)> cb);
        void setPointerCallback(
                std::function<void(PointerMoveEvent const&)> cb);
        void setDragCallback(
                std::function<void(PointerDragEvent const&)> cb);
        void setKeyCallback(std::function<void(KeyEvent const&)> cb);
        void setHoverCallback(std::function<void(HoverEvent const&)> cb);
        void setTextCallback(std::function<void(TextEvent const&)> cb);

        /** @brief Drive the window with a pointer button event as if it came
         * from the platform.
         *
         * Works uniformly across every backend.
         */
        void injectPointerButtonEvent(unsigned int pointerIndex,
                unsigned int buttonIndex, Vector2f pos, ButtonState buttonState);

        /** @brief Drive the window with a pointer move event. */
        void injectPointerMoveEvent(unsigned int pointerIndex, Vector2f pos);

        /** @brief Drive the window with a hover enter/leave event. */
        void injectHoverEvent(unsigned int pointerIndex, Vector2f pos,
                bool state);

        /** @brief Drive the window with a key event. */
        void injectKeyEvent(KeyState keyState, KeyCode keyCode,
                uint32_t modifiers, std::string text);

        /** @brief Drive the window with a text-input event. */
        void injectTextEvent(std::string text);

        /** @brief The window's implementation as concrete type `T`.
         *
         * Reached through any decorators wrapping it; throws `std::bad_cast` if
         * no impl in the chain has that type. Same-binary only.
         */
        template <class T>
        T const& getImpl() const
        {
            return const_cast<Window*>(this)->getImpl<T>();
        }

        template <class T>
        T& getImpl()
        {
            WindowImpl* impl = getImplOfType(std::type_index(typeid(T)));
            if (!impl)
                throw std::bad_cast();

            return static_cast<T&>(*impl);
        }

        /** @brief Reach the impl of a given concrete type through any decorators
         * wrapping this window, or null if none in the chain has that type.
         *
         * The non-throwing counterpart to `getImpl`. Same-binary only.
         */
        WindowImpl* getImplOfType(std::type_index type);

        /** @overload Typed form: the impl as `T*`, or null if none in the chain
         * is a `T`. Same-binary only. */
        template <class T>
        T* getImplOfType()
        {
            return static_cast<T*>(getImplOfType(std::type_index(typeid(T))));
        }

    protected:
        std::shared_ptr<WindowImpl> deferred_;
        inline WindowImpl* d() { return deferred_.get(); }
        inline WindowImpl const* d() const { return deferred_.get(); }
    };
}

