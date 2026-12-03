#pragma once

#include "cursor.h"
#include "textevent.h"
#include "pointerdragevent.h"
#include "pointerbuttonevent.h"
#include "pointermoveevent.h"
#include "keyevent.h"
#include "hoverevent.h"
#include "window.h"

#include <functional>
#include <string>
#include <optional>
#include <atomic>
#include <chrono>
#include <cstdint>

namespace ase
{
    class ASE_EXPORT GenericWindow
    {
    public:
        /**
         * @brief A window of a logical size at a scaling factor; its client
         * area is the size rounded to device pixels.
         */
        GenericWindow(Vector2i size, float scalingFactor);

        /**
         * @brief The logical size: the client area in device pixels divided
         * by the scaling factor, rounded.
         */
        Vector2i getSize() const;

        /**
         * @brief The client area in device pixels, as the platform reported
         * it.
         */
        Vector2i getScaledSize() const;

        void setScalingFactor(float factor);
        float getScalingFactor() const;
        float getWidth() const;
        float getHeight() const;

        std::string const& getTitle() const;
        void setTitle(std::string title);

        Cursor getCursor() const;
        void setCursor(Cursor cursor);

        void notifyClose();

        /**
         * @brief Set the client area in device pixels.
         */
        void resize(Vector2i pixelSize);

        /**
         * @brief The frame time this window next wants to render at, or nullopt
         * if quiesced.
         */
        std::optional<std::chrono::microseconds> nextFrameTime() const;

        /**
         * @brief The frame time this window last rendered at.
         */
        std::chrono::microseconds lastFrameTime() const;

        /** @brief The only member callable off the loop thread. */
        void requestFrame();

        void setFrameCallback(
                std::function<std::optional<std::chrono::microseconds>(
                    Frame const&)> callback);

        std::optional<std::chrono::microseconds> frame(Frame const& frame);

        void injectPointerButtonEvent(
                unsigned int pointerIndex,
                unsigned int buttonIndex,
                Vector2f pos,
                ButtonState buttonState);

        void injectPointerMoveEvent(unsigned int pointerIndex, Vector2f pos);
        void injectHoverEvent(unsigned int pointerIndex, Vector2f pos,
                bool state);
        void injectKeyEvent(KeyState keyState, KeyCode keyCode,
                uint32_t modifiers, std::string text);
        void injectTextEvent(std::string text);

        void setCloseCallback(std::function<void()> func);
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

    private:
        std::function<std::optional<std::chrono::microseconds>(Frame const&)>
            frameCallback_;
        std::function<void()> closeCallback_;
        std::function<void()> resizeCallback_;
        std::function<void()> redrawCallback_;
        std::function<void(PointerButtonEvent const& e)> buttonCallback_;
        std::function<void(PointerMoveEvent const& e)> pointerCallback_;
        std::function<void(PointerDragEvent const& e)> dragCallback_;
        std::function<void(KeyEvent const& e)> keyCallback_;
        std::function<void(HoverEvent const& e)> hoverCallback_;
        std::function<void(TextEvent const& e)> textCallback_;

        Vector2i size_;
        Vector2i pixelSize_;
        float scalingFactor_;

        std::optional<Vector2f> pointerPos_;
        // A new window wants its first frame immediately. Parenthesised to dodge
        // the Windows min() macro.
        std::optional<std::chrono::microseconds> nextFrame_ =
            (std::chrono::microseconds::min)();
        std::atomic<bool> frameRequested_{ false };
        std::chrono::microseconds lastFrameTime_{ 0 };
        bool hover_ = false;

        std::array<bool, 15> buttonPressedState_ = { {
            false, false, false, false,
            false, false, false, false,
            false, false, false, false,
            false, false, false
        }};

        std::array<Vector2f, 15> buttonDownPos_;

        std::string title_;
        Cursor cursor_;
    };
} // namespace ase

