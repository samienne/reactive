#pragma once

#include "windowimpl.h"
#include "genericwindow.h"
#include "rendercontext.h"
#include "presentstatus.h"
#include "vector.h"
#include "fence.h"

#include <btl/visibility.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ase
{
    class RenderQueue;
    struct Frame;

    /**
     * @brief The shared base every backend window derives from.
     *
     * Provides the render-context binding, the per-window present backpressure,
     * and the `GenericWindow` backends forward their callbacks and event
     * injection to; a backend implements only its surface-specific behaviour.
     */
    class ASE_EXPORT WindowBase : public WindowImpl
    {
    public:
        RenderContext& getRenderContext() override;

        void setFrameCallback(
                std::function<std::optional<std::chrono::microseconds>(
                    Frame const&)> cb) override;
        void setCloseCallback(std::function<void()> func) override;
        void setSuspendedCallback(std::function<void(bool)> func) override;
        void setResizeCallback(std::function<void()> func) override;
        void setButtonCallback(
                std::function<void(PointerButtonEvent const&)> cb) override;
        void setPointerCallback(
                std::function<void(PointerMoveEvent const&)> cb) override;
        void setDragCallback(
                std::function<void(PointerDragEvent const&)> cb) override;
        void setKeyCallback(std::function<void(KeyEvent const&)> cb) override;
        void setHoverCallback(std::function<void(HoverEvent const&)> cb) override;
        void setTextCallback(std::function<void(TextEvent const&)> cb) override;

        void injectPointerButtonEvent(unsigned int pointerIndex,
                unsigned int buttonIndex, Vector2f pos,
                ButtonState buttonState) override;
        void injectPointerMoveEvent(unsigned int pointerIndex,
                Vector2f pos) override;
        void injectHoverEvent(unsigned int pointerIndex, Vector2f pos,
                bool state) override;
        void injectKeyEvent(KeyState keyState, KeyCode keyCode,
                uint32_t modifiers, std::string text) override;
        void injectTextEvent(std::string text) override;

        void setCursor(Cursor cursor) override;
        Cursor getCursor() const override;

        void setTearingAllowed(bool value) override;
        bool isTearingAllowed() const override;

        Vector2i getSize() const override;
        float getScalingFactor() const override;

        bool isSuspended() const override;

    protected:
        /** @brief Bind the window to the render context it renders and presents
         * through, and size its `GenericWindow`.
         *
         * Every backend window passes the context it was made against together
         * with its initial size and scaling factor.
         */
        WindowBase(RenderContext& context, Vector2i size, float scalingFactor);

        /**
         * @brief Report whether the window can be presented.
         *
         * Loop thread only. A resume requests a frame.
         */
        void setSuspended(bool value);

        GenericWindow genericWindow_;

    private:
        friend class PlatformBase;

        // The frame time this window next wants to render at, or nullopt if
        // quiesced. The loop schedules its cadence from these across all windows.
        std::optional<std::chrono::microseconds> nextFrameTime() const;

        // The frame time this window last rendered at, or nullopt before its
        // first frame; the loop paces the next frame relative to it.
        std::optional<std::chrono::microseconds> lastFrameTime() const;

        // The frame time the last frame's callback asked for the next frame
        // at, or nullopt if it asked for none.
        std::optional<std::chrono::microseconds> askedFrameTime() const;

        virtual std::optional<std::chrono::microseconds> frame(
                Frame const& frame) = 0;

        /**
         * @brief Whether this window has a spare in-flight slot, without
         * blocking.
         *
         * Bounds how many of its frames are queued on the GPU at once; false
         * when the budget is full. Nothing calls back when a fence signals,
         * so the caller polls.
         */
        bool canAcquire() const;

        /**
         * @brief Submit this frame's fence on the window's own queue, behind
         * its draws and present, taking an in-flight slot until it signals.
         */
        void submitFrameFence();

        RenderContext context_;

        bool tearingAllowed_ = false;

        // This window's submitted frame fences not yet seen signaled; loop
        // thread only.
        std::vector<Fence> inFlight_;
    };
}
